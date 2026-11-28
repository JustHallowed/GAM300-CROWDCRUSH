#include "ReplayAgentTrack.h"
#include "Algo/BinarySearch.h"
#include "Algo/IsSorted.h"

namespace {
	constexpr int32 LaneZonesVersion = 3;	// First FReplayAgentTrack::Version with Defiance and bLastWalkFailed
	constexpr int32 ProfileIdVersion = 4;	// First FReplayAgentTrack::Version with the personality's id, name and colour
	constexpr int32 DisabledVersion = 5;	// First FReplayAgentTrack::Version with the personality's bDisabled
	constexpr int32 BlockedZonesVersion = 6;	// First one with the personality's BlockedZones (5 had only bDisabled: it blocked what a disabled agent did then)
	constexpr int32 LiftVersion = 7;	// First one with FReplayAgentState::bAboardLift and LiftExit

	FArchive& SerializePersonality(FArchive& Ar, FCrowdPersonality& Personality, int32 FileVersion) {
		Ar << Personality.Pace << Personality.Curiosity << Personality.Sociability << Personality.Patience
			<< Personality.Nervousness << Personality.WalkSpeed << Personality.PersonalSpace;
		if (FileVersion >= LaneZonesVersion) {
			Ar << Personality.Defiance;
		}
		if (FileVersion >= DisabledVersion) {
			Ar << Personality.bDisabled;
		}
		if (FileVersion >= BlockedZonesVersion) {
			Ar << Personality.BlockedZones;
		} else if (Personality.bDisabled) {
			// A version 5 file: a disabled agent kept out of standard gantries and escalators
			Personality.BlockedZones = uint8(ECrowdZoneKind::StandardGate | ECrowdZoneKind::Escalator);
		}
		return Ar;
	}

	/** Keeps only the last state at or before Time and the ones after it */
	void DropStatesBefore(TArray<FReplayAgentState>& States, double Time) {
		int32 LastBefore = INDEX_NONE;
		for (int32 Index = 0; Index < States.Num() && States[Index].Time <= Time; ++Index) {
			LastBefore = Index;
		}
		if (LastBefore > 0) {
			States.RemoveAt(0, LastBefore);
		}
	}

	bool IsRef(int32 Ref, int32 Num) {
		return Ref == INDEX_NONE || (Ref >= 0 && Ref < Num);
	}

	// Smallest size of an element in a file, for ReplayArchive::SerializeArray's checks (lower bounds: a bool is 4 bytes in an archive)
	constexpr int64 PoseBytes = 8;	// X, Y, Z, Yaw: 2 bytes each
	// Version 1 sizes: also the lower bounds of later versions, which only add fields
	constexpr int64 StateBytes = 8 + 4 + 4 + 12 + 1;	// Time, StepIndex, WaypointRef, Destination, flags (+ DecisionSeed from 2)
	constexpr int64 AgentBytes = 5 * 4 + 7 * 4 + 2 * 4;	// Five ints, the personality's seven floats, the two array counts
	constexpr int64 SpawnerTimerBytes = 8 + 4 + 4 + 4;	// Time, SpawnerRef, the two timer floats (+ RandomSeed, a flag from 2)

	constexpr int32 SeedsVersion = 2;	// First FReplayAgentTrack::Version with random seeds

	enum EStateFlags : uint8 {
		Wander = 1,
		ArrivedInCrowd = 2,
		HasSeed = 4,
		LastWalkFailed = 8,
		AboardLift = 16,
	};
}

bool FReplayAgentState::IsSameAs(const FReplayAgentState& Other) const {
	return StepIndex == Other.StepIndex && WaypointRef == Other.WaypointRef && bWander == Other.bWander
		&& bArrivedInCrowd == Other.bArrivedInCrowd && Destination.Equals(Other.Destination, 1.f)
		&& DecisionSeed == Other.DecisionSeed && bHasSeed == Other.bHasSeed && bLastWalkFailed == Other.bLastWalkFailed
		&& bAboardLift == Other.bAboardLift && (!bAboardLift || LiftExit.Equals(Other.LiftExit, 1.f));
}

void FReplayAgentState::Serialize(FArchive& Ar, FReplayAgentState& State, int32 FileVersion) {
	uint8 Flags = (State.bWander ? Wander : 0) | (State.bArrivedInCrowd ? ArrivedInCrowd : 0) | (State.bHasSeed ? HasSeed : 0)
		| (State.bLastWalkFailed ? LastWalkFailed : 0) | (State.bAboardLift ? AboardLift : 0);
	Ar << State.Time << State.StepIndex << State.WaypointRef << State.Destination << Flags;
	if (FileVersion >= SeedsVersion) {
		Ar << State.DecisionSeed;
	}
	State.bWander = (Flags & Wander) != 0;
	State.bArrivedInCrowd = (Flags & ArrivedInCrowd) != 0;
	State.bHasSeed = FileVersion >= SeedsVersion && (Flags & HasSeed) != 0;
	State.bLastWalkFailed = FileVersion >= LaneZonesVersion && (Flags & LastWalkFailed) != 0;
	State.bAboardLift = FileVersion >= LiftVersion && (Flags & AboardLift) != 0;
	if (State.bAboardLift) {
		Ar << State.LiftExit;
	}
}

void FReplaySpawnerTimer::Serialize(FArchive& Ar, FReplaySpawnerTimer& Timer, int32 FileVersion) {
	Ar << Timer.Time << Timer.SpawnerRef << Timer.InternalTimer << Timer.CurrentSpawnDelay;
	if (FileVersion >= SeedsVersion) {
		Ar << Timer.RandomSeed << Timer.bHasSeed;
	} else {
		Timer.bHasSeed = false;
	}
}

const FReplayAgentState* FReplayAgent::GetStateAt(double Time) const {
	if (States.IsEmpty()) {
		return nullptr;
	}
	// First state after Time, minus one
	const int32 After = Algo::UpperBoundBy(States, Time, &FReplayAgentState::Time);
	return &States[FMath::Max(After - 1, 0)];
}

void FReplayAgentTrack::Reset() {
	*this = FReplayAgentTrack();
}

void FReplayAgentTrack::SetOriginIfUnset(const FVector& Location) {
	if (!bHasOrigin) {
		Origin = Location.GridSnap(100.0);
		bHasOrigin = true;
	}
}

int32 FReplayAgentTrack::AddString(const FString& Value) {
	if (const int32* Found = StringIndex.Find(Value)) {
		return *Found;
	}
	const int32 Index = Strings.Add(Value);
	StringIndex.Add(Value, Index);
	return Index;
}

int32 FReplayAgentTrack::AddPoint(const FString& ClassPath, const FString& Name) {
	const FReplayPointKey Key{ AddString(ClassPath), AddString(Name) };
	if (const int32* Found = PointIndex.Find(Key)) {
		return *Found;
	}
	const int32 Index = Points.Add(Key);
	PointIndex.Add(Key, Index);
	return Index;
}

int32 FReplayAgentTrack::AddStepList(const FReplayStepList& List) {
	// A handful of spawners: a linear search is fine
	const int32 Found = StepLists.IndexOfByKey(List);
	return Found != INDEX_NONE ? Found : StepLists.Add(List);
}

const FString& FReplayAgentTrack::GetString(int32 Ref) const {
	static const FString Empty;
	return Strings.IsValidIndex(Ref) ? Strings[Ref] : Empty;
}

int32 FReplayAgentTrack::BeginSample(double Time) {
	check(SampleTimes.IsEmpty() || Time >= SampleTimes.Last());
	SampleTimes.Add(Time);
	CurrentSample = GetEndSample() - 1;
	return CurrentSample;
}

int32 FReplayAgentTrack::AddAgent(FReplayAgent&& Agent, FMassEntityHandle Handle) {
	Agent.FirstSample = CurrentSample;
	Agent.LiveHandle = Handle;
	const int32 Index = Agents.Add(MoveTemp(Agent));
	AgentOfHandle.Add(Handle, Index);
	return Index;
}

void FReplayAgentTrack::SetAgentSource(int32 AgentIndex, int32 SpawnerRef, int32 ConfigRef) {
	Agents[AgentIndex].SpawnerRef = SpawnerRef;
	Agents[AgentIndex].ConfigRef = ConfigRef;
}

int32 FReplayAgentTrack::FindLiveAgent(FMassEntityHandle Handle) const {
	const int32* Found = AgentOfHandle.Find(Handle);
	return Found ? *Found : INDEX_NONE;
}

void FReplayAgentTrack::AddPose(int32 AgentIndex, const FReplayPose& Pose) {
	FReplayAgent& Agent = Agents[AgentIndex];
	// One pose per sample, with no gaps: a live agent's poses always run up to the previous sample
	ensure(Agent.GetEndSample() == CurrentSample);
	Agent.Poses.Add(Pose);
}

void FReplayAgentTrack::AddState(int32 AgentIndex, const FReplayAgentState& State) {
	TArray<FReplayAgentState>& States = Agents[AgentIndex].States;
	if (States.IsEmpty() || !States.Last().IsSameAs(State)) {
		States.Add(State);
	}
}

void FReplayAgentTrack::AddSpawnerTimer(const FReplaySpawnerTimer& Timer) {
	SpawnerTimers.Add(Timer);
}

void FReplayAgentTrack::FinishSample() {
	for (auto It = AgentOfHandle.CreateIterator(); It; ++It) {
		FReplayAgent& Agent = Agents[It.Value()];
		if (Agent.GetEndSample() != CurrentSample + 1) {
			Agent.LiveHandle = FMassEntityHandle();
			It.RemoveCurrent();
		}
	}
	CurrentSample = INDEX_NONE;
}

int32 FReplayAgentTrack::FindSampleAt(double Time) const {
	const int32 After = Algo::UpperBound(SampleTimes, Time);
	return After == 0 ? INDEX_NONE : BaseSample + After - 1;
}

void FReplayAgentTrack::GetAgentsAt(double Time, TArray<FReplayAgentAtTime>& OutAgents) const {
	OutAgents.Reset();
	const int32 Sample = FindSampleAt(Time);
	if (Sample == INDEX_NONE) {
		return;
	}
	const int32 Next = Sample + 1;
	const bool bHasNext = Next < GetEndSample();
	const double Alpha = bHasNext ? FMath::Clamp((Time - GetSampleTime(Sample)) / FMath::Max(GetSampleTime(Next) - GetSampleTime(Sample), UE_DOUBLE_SMALL_NUMBER), 0.0, 1.0) : 0.0;

	for (int32 AgentIndex = 0; AgentIndex < Agents.Num(); ++AgentIndex) {
		const FReplayAgent& Agent = Agents[AgentIndex];
		if (Agent.FirstSample > Sample) {
			break;	// Spawn order: everyone after it spawned later too
		}
		// Gone before the next sample: it despawned in between, so it's already gone
		if (!Agent.HasSample(Sample) || (bHasNext && !Agent.HasSample(Next))) {
			continue;
		}
		FReplayAgentAtTime& Out = OutAgents.AddDefaulted_GetRef();
		Out.AgentIndex = AgentIndex;
		const FReplayPose& From = Agent.Poses[Sample - Agent.FirstSample];
		if (bHasNext) {
			FReplayPose::Lerp(From, Agent.Poses[Next - Agent.FirstSample], Alpha, Origin, Out.Location, Out.Yaw);
		} else {
			Out.Location = From.GetLocation(Origin);
			Out.Yaw = From.GetYaw();
		}
		Out.State = Agent.GetStateAt(Time);
	}
}

void FReplayAgentTrack::GetPositionsAtSample(int32 Sample, TArray<FVector>& OutPositions) const {
	OutPositions.Reset();
	for (const FReplayAgent& Agent : Agents) {
		if (Agent.FirstSample > Sample) {
			break;
		}
		if (Agent.HasSample(Sample)) {
			OutPositions.Add(Agent.Poses[Sample - Agent.FirstSample].GetLocation(Origin));
		}
	}
}

void FReplayAgentTrack::ForEachSamplePositions(int32 First, int32 Last, TFunctionRef<bool(int32 Sample)> ShouldVisit,
	TFunctionRef<void(int32 Sample, TConstArrayView<FVector> Positions)> Visit) const {
	First = FMath::Max(First, BaseSample);
	Last = FMath::Min(Last, GetEndSample() - 1);

	// The agents alive at the current sample: added as their first sample comes (spawn order), dropped after their last
	TArray<int32> Alive;
	TArray<FVector> Positions;
	int32 NextAgent = 0;
	for (int32 Sample = First; Sample <= Last; ++Sample) {
		for (; NextAgent < Agents.Num() && Agents[NextAgent].FirstSample <= Sample; ++NextAgent) {
			if (Agents[NextAgent].GetEndSample() > Sample) {
				Alive.Add(NextAgent);
			}
		}
		Alive.RemoveAllSwap([this, Sample](int32 Index) { return Agents[Index].GetEndSample() <= Sample; });
		if (!ShouldVisit(Sample)) {
			continue;
		}
		Positions.Reset();
		for (const int32 Index : Alive) {
			const FReplayAgent& Agent = Agents[Index];
			Positions.Add(Agent.Poses[Sample - Agent.FirstSample].GetLocation(Origin));
		}
		Visit(Sample, Positions);
	}
}

const FReplaySpawnerTimer* FReplayAgentTrack::FindSpawnerTimer(int32 SpawnerRef, double Time) const {
	for (int32 Index = Algo::UpperBoundBy(SpawnerTimers, Time, &FReplaySpawnerTimer::Time) - 1; Index >= 0; --Index) {
		if (SpawnerTimers[Index].SpawnerRef == SpawnerRef) {
			return &SpawnerTimers[Index];
		}
	}
	return nullptr;
}

void FReplayAgentTrack::Truncate(double Time) {
	const int32 Last = FindSampleAt(Time);
	SampleTimes.SetNum(Last == INDEX_NONE ? 0 : Last - BaseSample + 1);

	// Spawned after the last kept sample: a tail of the array
	int32 FirstRemoved = Agents.Num();
	while (FirstRemoved > 0 && (Last == INDEX_NONE || Agents[FirstRemoved - 1].FirstSample > Last)) {
		--FirstRemoved;
	}
	Agents.SetNum(FirstRemoved);

	for (FReplayAgent& Agent : Agents) {
		Agent.Poses.SetNum(FMath::Min(Agent.Poses.Num(), Last - Agent.FirstSample + 1));
		// The first state is kept even if it's later than Time (it's from the agent's first sample, which is at or before Time)
		for (int32 Index = Agent.States.Num() - 1; Index > 0 && Agent.States[Index].Time > Time; --Index) {
			Agent.States.RemoveAt(Index);
		}
		Agent.LiveHandle = FMassEntityHandle();
	}
	SpawnerTimers.SetNum(Algo::UpperBoundBy(SpawnerTimers, Time, &FReplaySpawnerTimer::Time));
	AgentOfHandle.Reset();
	CurrentSample = INDEX_NONE;
}

void FReplayAgentTrack::RestoreAt(double Time, TConstArrayView<FReplayAgentAtTime> Resumed, TConstArrayView<FMassEntityHandle> Handles) {
	check(Resumed.Num() == Handles.Num());
	const bool bNewSample = SampleTimes.IsEmpty() || SampleTimes.Last() < Time - UE_KINDA_SMALL_NUMBER;
	if (bNewSample) {
		BeginSample(Time);
	}
	for (int32 Index = 0; Index < Resumed.Num(); ++Index) {
		const int32 AgentIndex = Resumed[Index].AgentIndex;
		if (!Agents.IsValidIndex(AgentIndex) || !Handles[Index].IsSet()) {
			continue;
		}
		FReplayAgent& Agent = Agents[AgentIndex];
		if (bNewSample && Agent.GetEndSample() == CurrentSample) {
			Agent.Poses.Add(FReplayPose::Encode(Resumed[Index].Location, Resumed[Index].Yaw, Origin));
		}
		Agent.LiveHandle = Handles[Index];
		AgentOfHandle.Add(Handles[Index], AgentIndex);
	}
	CurrentSample = INDEX_NONE;
}

void FReplayAgentTrack::TrimBefore(double Time) {
	const int32 Drop = FMath::Min(Algo::LowerBound(SampleTimes, Time), SampleTimes.Num() - 1);
	if (Drop <= 0) {
		return;
	}
	SampleTimes.RemoveAt(0, Drop);
	BaseSample += Drop;

	Agents.RemoveAll([this](const FReplayAgent& Agent) { return Agent.GetEndSample() <= BaseSample; });
	for (FReplayAgent& Agent : Agents) {
		if (Agent.FirstSample < BaseSample) {
			Agent.Poses.RemoveAt(0, BaseSample - Agent.FirstSample);
			Agent.FirstSample = BaseSample;
		}
		DropStatesBefore(Agent.States, Time);
	}
	// Each spawner's last timer before the cut is kept: it's still its state at the start
	TSet<int32> Seen;
	for (int32 Index = SpawnerTimers.Num() - 1; Index >= 0; --Index) {
		FReplaySpawnerTimer& Timer = SpawnerTimers[Index];
		if (Timer.Time < Time) {
			bool bAlreadySeen = false;
			Seen.Add(Timer.SpawnerRef, &bAlreadySeen);
			if (bAlreadySeen) {
				SpawnerTimers.RemoveAt(Index);
			}
		} else {
			Seen.Add(Timer.SpawnerRef);
		}
	}
	RebuildLookups();
}

void FReplayAgentTrack::Serialize(FArchive& Ar) {
	if (Ar.IsSaving()) {
		SerializeFields(Ar);
		return;
	}
	// Read into a new track and keep it only if it's whole and makes sense: a bad file leaves this one alone
	FReplayAgentTrack Loaded;
	Loaded.SerializeFields(Ar);
	if (Ar.IsError() || !Loaded.IsConsistent()) {
		Ar.SetError();
		return;
	}
	*this = MoveTemp(Loaded);
	RebuildLookups();
	CurrentSample = INDEX_NONE;
}

void FReplayAgentTrack::SerializeFields(FArchive& Ar) {
	// Saving writes the current version; loading reads the file's (older ones lack fields added since)
	const int32 FileVersion = ReplayArchive::SerializeVersion(Ar, Version);
	Ar << Origin << bHasOrigin << BaseSample;
	ReplayArchive::SerializeArray(Ar, SampleTimes, sizeof(double));
	ReplayArchive::SerializeArray(Ar, Strings, sizeof(int32));
	ReplayArchive::SerializeArray(Ar, Points, 2 * sizeof(int32));
	ReplayArchive::SerializeArray(Ar, StepLists, sizeof(int32));
	ReplayArchive::SerializeArray(Ar, SpawnerTimers, SpawnerTimerBytes, [FileVersion](FArchive& InAr, FReplaySpawnerTimer& Timer) {
		FReplaySpawnerTimer::Serialize(InAr, Timer, FileVersion);
	});
	ReplayArchive::SerializeArray(Ar, Agents, AgentBytes, [FileVersion](FArchive& InAr, FReplayAgent& Agent) {
		InAr << Agent.FirstSample << Agent.SpawnerRef << Agent.ConfigRef << Agent.ProfileRef << Agent.StepListRef;
		if (FileVersion >= ProfileIdVersion) {
			InAr << Agent.ProfileNameRef << Agent.ProfileColor;
		}
		SerializePersonality(InAr, Agent.Personality, FileVersion);
		ReplayArchive::SerializeArray(InAr, Agent.Poses, PoseBytes);
		ReplayArchive::SerializeArray(InAr, Agent.States, StateBytes, [FileVersion](FArchive& StateAr, FReplayAgentState& State) {
			FReplayAgentState::Serialize(StateAr, State, FileVersion);
		});
		Agent.LiveHandle = FMassEntityHandle();
	});
}

bool FReplayAgentTrack::IsConsistent() const {
	if (BaseSample < 0 || !Algo::IsSorted(SampleTimes) || !Algo::IsSorted(SpawnerTimers, [](const FReplaySpawnerTimer& A, const FReplaySpawnerTimer& B) { return A.Time < B.Time; })) {
		return false;
	}
	for (const FReplayPointKey& Point : Points) {
		if (!Strings.IsValidIndex(Point.ClassRef) || !Strings.IsValidIndex(Point.NameRef)) {
			return false;
		}
	}
	for (const FReplaySpawnerTimer& Timer : SpawnerTimers) {
		if (!Points.IsValidIndex(Timer.SpawnerRef)) {
			return false;
		}
	}
	int32 PreviousFirst = BaseSample;
	for (const FReplayAgent& Agent : Agents) {
		if (Agent.FirstSample < PreviousFirst || Agent.Poses.IsEmpty() || Agent.GetEndSample() > GetEndSample() || Agent.States.IsEmpty()
			|| !IsRef(Agent.SpawnerRef, Points.Num()) || !IsRef(Agent.ConfigRef, Strings.Num()) || !IsRef(Agent.ProfileRef, Strings.Num()) || !IsRef(Agent.ProfileNameRef, Strings.Num())
			|| !IsRef(Agent.StepListRef, StepLists.Num())) {
			return false;
		}
		PreviousFirst = Agent.FirstSample;
		for (const FReplayAgentState& State : Agent.States) {
			if (!IsRef(State.WaypointRef, Points.Num())) {
				return false;
			}
		}
	}
	return true;
}

void FReplayAgentTrack::RebuildLookups() {
	AgentOfHandle.Reset();
	for (int32 Index = 0; Index < Agents.Num(); ++Index) {
		if (Agents[Index].LiveHandle.IsSet()) {
			AgentOfHandle.Add(Agents[Index].LiveHandle, Index);
		}
	}
	StringIndex.Reset();
	for (int32 Index = 0; Index < Strings.Num(); ++Index) {
		StringIndex.Add(Strings[Index], Index);
	}
	PointIndex.Reset();
	for (int32 Index = 0; Index < Points.Num(); ++Index) {
		PointIndex.Add(Points[Index], Index);
	}
}
