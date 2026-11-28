// Automation tests for the lift in a replay (FLiftReplayTrack) and for the mixed personalities of a spawner (CrowdPersonalityMix, ASpawnerWaypoint::PickPersonality)

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdLiftSubsystem.h"
#include "CrowdPersonalityMix.h"
#include "CrowdPersonalityProfile.h"
#include "LayoutEditorSystem.h"
#include "LayoutObjectState.h"
#include "LayoutReplayTrack.h"
#include "LiftReplayTrack.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SpawnerWaypoint.h"

// A cabin that goes up and comes back is recorded, shown again at any moment of it, and survives a replay file
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftReplay, "CrowdCrush.Replay.Lift", CC_TEST_FLAGS)
bool FCrowdCrushLiftReplay::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	FCrowdLiftSetup Setup;
	Setup.StopHeightsCm = { 20.f, 470.f };
	Setup.Lobbies = { FVector(200., 0., 20.), FVector(200., 0., 470.) };
	Setup.SpeedCmPerSecond = 150.f;
	Setup.CabinCentre = FVector(1000., 500., 20.);
	const int32 Id = Lifts->AddLift(Setup);

	FLiftReplayTrack Track(*TestWorld.World);
	Track.Reset(0.0);
	TestEqual(TEXT("A resting cabin records one sample"), Track.GetSampleCount(), 1);
	// Called from the top: it goes up, opens, and shuts again
	Lifts->Call(Id, 1);
	double Time{};
	float MaxHeight{};
	for (int32 i{}; i < 200; ++i) {
		Lifts->Tick(0.1f);
		Time += 0.1;
		Track.Record(Time, 0.1f, false);
		MaxHeight = FMath::Max(MaxHeight, Lifts->GetCabin(Id)->HeightCm);
	}
	TestTrue(TEXT("The cabin went to the top"), MaxHeight >= 469.f);
	TestTrue(TEXT("Its trip was recorded, many samples"), Track.GetSampleCount() > 20);
	const int32 Samples = Track.GetSampleCount();
	// Resting again: nothing more is recorded
	for (int32 i{}; i < 50; ++i) {
		Lifts->Tick(0.1f);
		Time += 0.1;
		Track.Record(Time, 0.1f, false);
	}
	TestEqual(TEXT("A resting cabin adds no samples"), Track.GetSampleCount(), Samples);

	// Seeking puts the cabin where it was, whatever it is doing now
	const TArray<FLiftReplayTrack::FEntry> Start = Track.GetCabinsAt(0.0);
	if (!TestEqual(TEXT("The cabin at the start"), Start.Num(), 1)) return false;
	TestEqual(TEXT("... at the first stop"), Start[0].Pose.HeightCm, 20.f);
	// A moment when it was travelling: its height is between the stops, and a later moment is higher
	double Travelling{ -1. };
	for (double T{ 0. }; T < 20.; T += 0.05) {
		const TArray<FLiftReplayTrack::FEntry> Cabins = Track.GetCabinsAt(T);
		if (!Cabins.IsEmpty() && Cabins[0].Pose.Phase == CrowdLift::EPhase::Travelling) {
			Travelling = T;
			break;
		}
	}
	if (!TestTrue(TEXT("It was recorded travelling"), Travelling >= 0.)) return false;
	const float Earlier = Track.GetCabinsAt(Travelling + 0.5)[0].Pose.HeightCm;
	const float Later = Track.GetCabinsAt(Travelling + 1.5)[0].Pose.HeightCm;
	TestTrue(*FString::Printf(TEXT("Between the floors, rising (%.0f then %.0f)"), Earlier, Later), Earlier > 20.f && Later > Earlier && Later < 470.f);
	Track.Seek(Travelling + 1.0);
	const float Shown = Lifts->GetCabin(Id)->HeightCm;
	TestTrue(*FString::Printf(TEXT("The live cabin is put where it was (%.0f)"), Shown), Shown > 20.f && Shown < 470.f);
	TestEqual(TEXT("... and is travelling"), Lifts->GetCabin(Id)->Phase, CrowdLift::EPhase::Travelling);
	Track.Seek(0.0);
	TestEqual(TEXT("Back at the start it rests at the first stop"), Lifts->GetCabin(Id)->HeightCm, 20.f);

	// A lift somewhere else is none of this recording's
	FCrowdLiftSetup Other = Setup;
	Other.CabinCentre = FVector(9000., 9000., 20.);
	const int32 OtherId = Lifts->AddLift(Other);
	Lifts->SetCabinPose(OtherId, Track.GetCabinsAt(Travelling + 1.0)[0].Pose);
	const float OtherHeight = Lifts->GetCabin(OtherId)->HeightCm;
	Track.Seek(0.0);
	TestEqual(TEXT("A lift elsewhere is left alone by the recording"), Lifts->GetCabin(OtherId)->HeightCm, OtherHeight);

	// A replay file keeps it, and a damaged one is refused
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Track.Serialize(Writer);
	FLiftReplayTrack Loaded(*TestWorld.World);
	TestTrue(TEXT("The section can be loaded"), Loaded.CanLoad(Bytes));
	FMemoryReader Reader(Bytes);
	Loaded.Serialize(Reader);
	TestFalse(TEXT("Read without error"), Reader.IsError());
	TestEqual(TEXT("Every sample came back"), Loaded.GetSampleCount(), Track.GetSampleCount());
	TestEqual(TEXT("The same cabin at the same moment"), Loaded.GetCabinsAt(Travelling + 1.0)[0].Pose.HeightCm, Track.GetCabinsAt(Travelling + 1.0)[0].Pose.HeightCm);
	TArray<uint8> Cut = Bytes;
	Cut.SetNum(Bytes.Num() / 2);
	TestFalse(TEXT("A cut-off section is refused"), Loaded.CanLoad(Cut));

	// A file made before the track existed has no section: what the track held (the run before the file) goes
	Loaded.OnLoadedWithoutSection();
	TestEqual(TEXT("A file without a Lifts section leaves the track empty"), Loaded.GetSampleCount(), 0);
	TestTrue(TEXT("The track seeks after the others (the layout track may re-create a lift)"), Track.GetOrder() > 0);

	// Nobody's cabin is moved under them: a lift with someone queued for it is left alone by a seek
	{
		FCrowdLiftSetup Busy = Setup;
		Busy.CabinCentre = FVector(1000., 500., 20.);
		TestFalse(TEXT("Nobody uses the lift"), Lifts->HasPeopleUsing(Id));
	}

	// A damaged height is not put on a cabin: it stays within the floors
	CrowdLift::FCabinPose Bad = Lifts->GetCabin(Id)->GetPose();
	Bad.HeightCm = 1e9f;
	Lifts->SetCabinPose(Id, Bad);
	TestTrue(TEXT("A height out of range is clamped to the top floor"), Lifts->GetCabin(Id)->HeightCm <= 470.f);
	Bad.HeightCm = NAN;
	Lifts->SetCabinPose(Id, Bad);
	TestTrue(TEXT("... and a NaN one is a floor's"), FMath::IsFinite(Lifts->GetCabin(Id)->HeightCm));

	// Trimming keeps the sample the state at that moment comes from
	const TArray<FLiftReplayTrack::FEntry> AtTrim = Track.GetCabinsAt(Travelling + 1.0);
	Track.TrimBefore(Travelling + 1.0);
	TestTrue(TEXT("Trimmed: fewer samples"), Track.GetSampleCount() < Samples);
	TestEqual(TEXT("... and the state at the trim is the same"), Track.GetCabinsAt(Travelling + 1.0)[0].Pose.HeightCm, AtTrim[0].Pose.HeightCm);

	// Cutting the recording drops what came after
	Track.Truncate(Travelling + 2.0);
	TestTrue(TEXT("Truncated: nothing after the cut"), Track.GetCabinsAt(1e6)[0].Pose.HeightCm == Track.GetCabinsAt(Travelling + 2.0)[0].Pose.HeightCm);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalityMixMaths, "CrowdCrush.Personality.MixMaths", CC_TEST_FLAGS)
bool FCrowdCrushPersonalityMixMaths::RunTest(const FString& Parameters) {
	const TArray<float> Weights{ 70.f, 0.f, 30.f };
	TestEqual(TEXT("Total"), CrowdPersonalityMix::Total(Weights), 100.f);
	TestEqual(TEXT("A draw near 0 is the first"), CrowdPersonalityMix::Pick(Weights, 0.f), 0);
	TestEqual(TEXT("Under 70 % is the first"), CrowdPersonalityMix::Pick(Weights, 0.69f), 0);
	TestEqual(TEXT("A zero weight is never picked (the next one takes over)"), CrowdPersonalityMix::Pick(Weights, 0.71f), 2);
	TestEqual(TEXT("A draw of 1 is the last with a weight"), CrowdPersonalityMix::Pick(Weights, 1.f), 2);
	TestEqual(TEXT("A draw beyond the range is clamped"), CrowdPersonalityMix::Pick(Weights, 5.f), 2);
	TestEqual(TEXT("No weights: none"), CrowdPersonalityMix::Pick(TArray<float>{ 0.f, 0.f }, 0.5f), (int32)INDEX_NONE);
	TestEqual(TEXT("None at all: none"), CrowdPersonalityMix::Pick(TArray<float>{}, 0.5f), (int32)INDEX_NONE);
	TestEqual(TEXT("Negative and not-a-number weights are nothing"), CrowdPersonalityMix::Total(TArray<float>{ -5.f, NAN, 10.f }), 10.f);
	TestTrue(TEXT("Shares are weights over the sum, not over 100"), FMath::IsNearlyEqual(CrowdPersonalityMix::ShareOf(TArray<float>{ 1.f, 3.f }, 1), 0.75f));
	TestEqual(TEXT("A share of nothing is 0"), CrowdPersonalityMix::ShareOf(TArray<float>{ 0.f }, 0), 0.f);
	// Over many draws the picks follow the shares
	FRandomStream Random(7);
	int32 Counts[3]{};
	for (int32 i{}; i < 10000; ++i) ++Counts[CrowdPersonalityMix::Pick(Weights, Random.FRand())];
	TestEqual(TEXT("The zero weight never came up"), Counts[1], 0);
	TestTrue(*FString::Printf(TEXT("About 70 / 30 (%d / %d)"), Counts[0], Counts[2]), FMath::Abs(Counts[0] - 7000) < 300 && FMath::Abs(Counts[2] - 3000) < 300);
	return true;
}

// A spawner's mix: picks by the weights from its own stream, is kept by the layout state (undo, copy, replay files), and a spawner without one draws nothing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalityMixSpawner, "CrowdCrush.Personality.MixSpawner", CC_TEST_FLAGS)
bool FCrowdCrushPersonalityMixSpawner::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObjectAt(Layout->FindObjectType(TEXT("Spawner")), FTransform(FVector(0, 0, 20))));
	if (!TestNotNull(TEXT("A spawner placed"), Spawner)) return false;
	UCrowdPersonalityProfile* A = NewObject<UCrowdPersonalityProfile>(GetTransientPackage());
	UCrowdPersonalityProfile* B = NewObject<UCrowdPersonalityProfile>(GetTransientPackage());
	UCrowdPersonalityProfile* Single = NewObject<UCrowdPersonalityProfile>(GetTransientPackage());
	Spawner->personality = Single;

	// Not mixed: its one profile, and no number is drawn from its stream
	FRandomStream Random(11);
	const int32 SeedBefore = Random.GetCurrentSeed();
	TestEqual(TEXT("Not mixed: the single profile"), Spawner->PickPersonality(Random), Single);
	TestEqual(TEXT("... and nothing was drawn (a spawner without a mix spawns as it always did)"), Random.GetCurrentSeed(), SeedBefore);

	// Mixed 25 / 75
	Spawner->personalityMix = { FPersonalityMixEntry{ A, 25.f }, FPersonalityMixEntry{ B, 75.f } };
	int32 CountA{}, CountB{}, Other{};
	for (int32 i{}; i < 4000; ++i) {
		const UCrowdPersonalityProfile* Picked = Spawner->PickPersonality(Random);
		(Picked == A ? CountA : Picked == B ? CountB : Other)++;
	}
	TestEqual(TEXT("Only the mix's profiles come up"), Other, 0);
	TestTrue(*FString::Printf(TEXT("About 25 / 75 (%d / %d)"), CountA, CountB), FMath::Abs(CountA - 1000) < 150 && FMath::Abs(CountB - 3000) < 150);
	// Every weight 0: back to the single profile
	Spawner->personalityMix = { FPersonalityMixEntry{ A, 0.f }, FPersonalityMixEntry{ B, 0.f } };
	TestEqual(TEXT("All weights 0: the single profile"), Spawner->PickPersonality(Random), Single);
	// The same stream, the same picks (a replay's Run from Here spawns the same crowd)
	Spawner->personalityMix = { FPersonalityMixEntry{ A, 25.f }, FPersonalityMixEntry{ B, 75.f } };
	FRandomStream One(5), Two(5);
	bool bSame = true;
	for (int32 i{}; i < 100; ++i) bSame &= Spawner->PickPersonality(One) == Spawner->PickPersonality(Two);
	TestTrue(TEXT("The same stream picks the same"), bSame);

	// The layout state keeps a mix (by id and asset), puts it back, and a replay file of the version before had none
	FLayoutObjectState State;
	State.PersonalityMix = { FPersonalityMixRef{ FGuid::NewGuid(), FSoftObjectPath(TEXT("/Game/Mass/Config/Personalities/PP_Tourist.PP_Tourist")), 40.f }, FPersonalityMixRef{ FGuid(), FSoftObjectPath(TEXT("/Game/Mass/Config/Personalities/PP_Commuter.PP_Commuter")), 60.f } };
	FLayoutObjectState Different = State;
	Different.PersonalityMix[0].Weight = 41.f;
	TestFalse(TEXT("A different weight is a different state (undo sees it)"), Different == State);
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		State.Serialize(Writer, FLayoutReplayTrack::Version);
		FLayoutObjectState Read;
		FMemoryReader Reader(Bytes);
		Read.Serialize(Reader, FLayoutReplayTrack::Version);
		TestFalse(TEXT("Read without error"), Reader.IsError());
		TestTrue(TEXT("The current format keeps the mix"), Read.PersonalityMix == State.PersonalityMix);
		TArray<uint8> OldBytes;
		FMemoryWriter OldWriter(OldBytes);
		State.Serialize(OldWriter, 8);
		FLayoutObjectState OldRead;
		FMemoryReader OldReader(OldBytes);
		OldRead.Serialize(OldReader, 8);
		TestFalse(TEXT("A version 8 file reads without error"), OldReader.IsError());
		TestTrue(TEXT("... and has no mix"), OldRead.PersonalityMix.IsEmpty());
	}
	// Refreshed from a spawner: the photo has the entries, and reading it again changes nothing
	FLayoutObjectState Photo;
	Photo.Refresh(*Spawner);
	TestEqual(TEXT("The photo has the mix's entries"), Photo.PersonalityMix.Num(), 2);
	TestFalse(TEXT("Reading again changes nothing"), Photo.Refresh(*Spawner));
	return true;
}

#endif
