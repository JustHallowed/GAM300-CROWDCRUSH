#include "LiftReplayTrack.h"

#include "Algo/BinarySearch.h"
#include "CrowdLiftSubsystem.h"
#include "Engine/World.h"
#include "Serialization/MemoryReader.h"

namespace {
	bool SameEntries(const TArray<FLiftReplayTrack::FEntry>& A, const TArray<FLiftReplayTrack::FEntry>& B) {
		if (A.Num() != B.Num()) return false;
		for (int32 Index{}; Index < A.Num(); ++Index) {
			if (!A[Index].Anchor.Equals(B[Index].Anchor, 0.5f) || !(A[Index].Pose == B[Index].Pose)) return false;
		}
		return true;
	}

	void SerializePose(FArchive& Ar, CrowdLift::FCabinPose& Pose) {
		uint8 Phase{ uint8(Pose.Phase) };
		Ar << Phase << Pose.Stop << Pose.TargetStop << Pose.Direction << Pose.PhaseSeconds << Pose.HeightCm << Pose.Calls << Pose.Requests;
		if (Ar.IsLoading()) Pose.Phase = Phase <= uint8(CrowdLift::EPhase::DoorsOpening) ? CrowdLift::EPhase(Phase) : CrowdLift::EPhase::Idle;
	}

	// A resting cabin keeps no clock: a pose that stays the same is one sample, not ten a second
	void Normalise(CrowdLift::FCabinPose& Pose) {
		if (Pose.Phase == CrowdLift::EPhase::Idle) Pose.PhaseSeconds = 0.f;
	}

	// Of an entry: three floats of anchor, a phase, three bytes, two floats, two masks
	constexpr int64 EntryBytes{ 3 * sizeof(float) + 1 + 3 + 2 * sizeof(float) + 2 * sizeof(uint32) };
}

FLiftReplayTrack::FLiftReplayTrack(UWorld& InWorld) : World(&InWorld) {}

void FLiftReplayTrack::Collect(TArray<FEntry>& Out) const {
	const UWorld* Live{ World.Get() };
	const UCrowdLiftSubsystem* Lifts{ Live ? Live->GetSubsystem<UCrowdLiftSubsystem>() : nullptr };
	if (!Lifts) return;
	TArray<int32> Ids;
	Lifts->GetLiftIds(Ids);
	for (const int32 Id : Ids) {
		FEntry Entry;
		FVector Anchor;
		if (!Lifts->GetCabinPose(Id, Entry.Pose, Anchor)) continue;
		Entry.Anchor = FVector3f(Anchor);
		Normalise(Entry.Pose);
		Out.Add(Entry);
	}
	// By where they stand, as they are matched (the ids change with every rebuilt lift), so the same lifts compare equal sample to sample
	Out.Sort([](const FEntry& A, const FEntry& B) { return A.Anchor.X != B.Anchor.X ? A.Anchor.X < B.Anchor.X : (A.Anchor.Y != B.Anchor.Y ? A.Anchor.Y < B.Anchor.Y : A.Anchor.Z < B.Anchor.Z); });
}

void FLiftReplayTrack::Reset(double Time) {
	Samples.Reset();
	TimeSinceSample = 0.f;
	Record(Time, 0.f, true);
}

void FLiftReplayTrack::Record(double Time, float DeltaTime, bool bForce) {
	TimeSinceSample += DeltaTime;
	if (!bForce && TimeSinceSample < SampleInterval) return;
	TimeSinceSample = 0.f;
	FSample Sample;
	Sample.Time = Time;
	Collect(Sample.Lifts);
	// Nothing changed (or no lifts at all, and none before): no sample
	if (Samples.IsEmpty() ? Sample.Lifts.IsEmpty() : SameEntries(Samples.Last().Lifts, Sample.Lifts)) return;
	// A sample at the same moment replaces the last one (a forced one after a truncate)
	if (!Samples.IsEmpty() && Samples.Last().Time >= Time) Samples.Pop();
	Samples.Add(MoveTemp(Sample));
}

TArray<FLiftReplayTrack::FEntry> FLiftReplayTrack::GetCabinsAt(double Time) const {
	if (Samples.IsEmpty()) return {};
	// The last sample at or before Time
	const int32 Index{ Algo::UpperBoundBy(Samples, Time, [](const FSample& Sample) { return Sample.Time; }) - 1 };
	if (Index < 0) return Samples[0].Lifts;
	TArray<FEntry> Cabins{ Samples[Index].Lifts };
	if (!Samples.IsValidIndex(Index + 1)) return Cabins;
	const FSample& Before{ Samples[Index] };
	const FSample& After{ Samples[Index + 1] };
	const double Span{ After.Time - Before.Time };
	if (Span <= UE_DOUBLE_SMALL_NUMBER) return Cabins;
	const float Alpha{ float(FMath::Clamp((Time - Before.Time) / Span, 0.0, 1.0)) };
	for (FEntry& Entry : Cabins) {
		const FEntry* Next{ After.Lifts.FindByPredicate([&Entry](const FEntry& Other) { return Other.Anchor.Equals(Entry.Anchor, 0.5f); }) };
		// Only the same step of the same trip is eased: a different phase or stop is a different thing
		if (!Next || Next->Pose.Phase != Entry.Pose.Phase || Next->Pose.Stop != Entry.Pose.Stop || Next->Pose.TargetStop != Entry.Pose.TargetStop) continue;
		Entry.Pose.HeightCm = FMath::Lerp(Entry.Pose.HeightCm, Next->Pose.HeightCm, Alpha);
		Entry.Pose.PhaseSeconds = FMath::Lerp(Entry.Pose.PhaseSeconds, Next->Pose.PhaseSeconds, Alpha);
	}
	return Cabins;
}

void FLiftReplayTrack::Seek(double Time) {
	UWorld* Live{ World.Get() };
	UCrowdLiftSubsystem* Lifts{ Live ? Live->GetSubsystem<UCrowdLiftSubsystem>() : nullptr };
	if (!Lifts || Lifts->GetNumLifts() == 0) return;
	const TArray<FEntry> Cabins{ GetCabinsAt(Time) };
	if (Cabins.IsEmpty()) return;
	TArray<int32> Ids;
	Lifts->GetLiftIds(Ids);
	for (const int32 Id : Ids) {
		CrowdLift::FCabinPose Current;
		FVector Anchor;
		if (!Lifts->GetCabinPose(Id, Current, Anchor)) continue;
		// The recorded cabin that stood where this one does
		const FEntry* Found{ nullptr };
		double Best{ SameLiftCm };
		for (const FEntry& Entry : Cabins) {
			const double Distance{ FVector::Dist(FVector(Entry.Anchor), Anchor) };
			if (Distance <= Best) {
				Best = Distance;
				Found = &Entry;
			}
		}
		// Not under people riding it or waiting for it (a guided run seeks while the lift is live): they would find the cabin moved
		if (!Found || Lifts->HasPeopleUsing(Id)) continue;
		// Nobody asked for the stops the recorded riders asked for: they are placed where the lift would let them out, not aboard
		CrowdLift::FCabinPose Pose{ Found->Pose };
		Pose.Requests = 0;
		Lifts->SetCabinPose(Id, Pose);
	}
}

void FLiftReplayTrack::Truncate(double Time) {
	while (!Samples.IsEmpty() && Samples.Last().Time > Time) Samples.Pop();
	TimeSinceSample = 0.f;
	// What the cabins are doing now carries on from the end
	Record(Time, 0.f, true);
}

void FLiftReplayTrack::TrimBefore(double Time) {
	// Keep the sample the state at Time comes from
	const int32 Keep{ Algo::UpperBoundBy(Samples, Time, [](const FSample& Sample) { return Sample.Time; }) - 1 };
	if (Keep > 0) Samples.RemoveAt(0, Keep);
}

void FLiftReplayTrack::SerializeSamples(FArchive& Ar, TArray<FSample>& InOut) const {
	ReplayArchive::SerializeArray(Ar, InOut, sizeof(double) + sizeof(int32), [](FArchive& InAr, FSample& Sample) {
		InAr << Sample.Time;
		ReplayArchive::SerializeArray(InAr, Sample.Lifts, EntryBytes, [](FArchive& EntryAr, FEntry& Entry) {
			EntryAr << Entry.Anchor.X << Entry.Anchor.Y << Entry.Anchor.Z;
			SerializePose(EntryAr, Entry.Pose);
		});
	});
}

void FLiftReplayTrack::Serialize(FArchive& Ar) {
	ReplayArchive::SerializeVersion(Ar, Version);
	if (Ar.IsError()) return;
	if (Ar.IsLoading()) {
		// All or nothing: a damaged section leaves the track as it was
		TArray<FSample> Loaded;
		SerializeSamples(Ar, Loaded);
		// Times that go forward, or the search by time is wrong
		for (int32 Index{}; Index < Loaded.Num() && !Ar.IsError(); ++Index) {
			if (!FMath::IsFinite(Loaded[Index].Time) || (Index > 0 && Loaded[Index].Time < Loaded[Index - 1].Time)) Ar.SetError();
		}
		if (!Ar.IsError()) Samples = MoveTemp(Loaded);
	} else {
		SerializeSamples(Ar, Samples);
	}
}

bool FLiftReplayTrack::CanLoad(const TArray<uint8>& Bytes) const {
	FMemoryReader Reader(Bytes);
	ReplayArchive::SerializeVersion(Reader, Version);
	TArray<FSample> Check;
	if (!Reader.IsError()) SerializeSamples(Reader, Check);
	for (int32 Index{}; Index < Check.Num() && !Reader.IsError(); ++Index) {
		if (!FMath::IsFinite(Check[Index].Time) || (Index > 0 && Check[Index].Time < Check[Index - 1].Time)) Reader.SetError();
	}
	return !Reader.IsError();
}
