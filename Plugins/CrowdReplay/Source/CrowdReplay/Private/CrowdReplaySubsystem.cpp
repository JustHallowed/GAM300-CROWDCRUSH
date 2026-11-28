#include "CrowdReplaySubsystem.h"
#include "CrowdAvoidanceBody.h"

#include "BaseWaypoint.h"
#include "ControllerEndFragment.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "CrowdAgentFragment.h"
#include "CrowdLiftSubsystem.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdReplayLog.h"
#include "CrowdReplaySettings.h"
#include "CrowdSimulationSubsystem.h"
#include "LiftReplayTrack.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Mass/EntityFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassSpawnerSubsystem.h"
#include "MassVisualizationTrait.h"
#include "MassVisualizer.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ReplayPreviewActor.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SpawnerWaypoint.h"
#include "WaypointHandlerSubsystem.h"

namespace CrowdReplay {
	const UCrowdPersonalityProfile* ResolveRecordedProfile(UCrowdPersonalityLibrary& Library, const FString& Ref, const FString& Name,
		const FLinearColor& Color) {
		if (Ref.IsEmpty()) {
			return nullptr;
		}
		FGuid Id;
		if (FGuid::Parse(Ref, Id)) {
			const UCrowdPersonalityProfile* Profile = Library.FindById(Id);
			return Profile ? Profile : Library.GetOrMakeStandIn(Id, Name, Color);
		}
		return Library.FindCopyOfAssetOrAsset(FSoftObjectPath(Ref));
	}

	constexpr uint32 FileMagic = 0x50524343;	// "CCRP"

	/** Format of the file header (magic, version, compression); a newer one is refused */
	constexpr int32 FileVersion = 1;

	/** The recording is trimmed once it's this much longer than the cap, not every frame */
	constexpr double TrimSlack = 30.0;

	/** zlib shrinks data at most about 1000 times: a file claiming more is damaged (and mustn't make us allocate it) */
	constexpr int64 MaxCompressionRatio = 1100;

	FTransform AgentTransform(const FReplayAgentAtTime& Agent) {
		return FTransform(FRotator(0.0, Agent.Yaw, 0.0), Agent.Location);
	}

	FString PathOf(const UObject* Object) {
		return Object ? Object->GetPathName() : FString();
	}

	/** Restored agents that can share a spawn call and their spawner's set-up */
	struct FRestoreGroup {
		int32 ConfigRef = INDEX_NONE;
		int32 StepListRef = INDEX_NONE;
		int32 SpawnerRef = INDEX_NONE;
		int32 ProfileRef = INDEX_NONE;

		bool operator==(const FRestoreGroup& Other) const = default;
		friend uint32 GetTypeHash(const FRestoreGroup& Group) {
			return HashCombine(HashCombine(::GetTypeHash(Group.ConfigRef), ::GetTypeHash(Group.StepListRef)),
				HashCombine(::GetTypeHash(Group.SpawnerRef), ::GetTypeHash(Group.ProfileRef)));
		}
	};

	/** A replay file's payload, read and checked before anything is replaced */
	struct FLoadedRecording {
		FString Level;
		double StartTime = 0.0;
		double EndTime = 0.0;
		FReplayAgentTrack Agents;
		TArray<TPair<FString, TArray<uint8>>> Tracks;	// Each track's section by name
	};
}

const TCHAR* const UCrowdReplaySubsystem::FileExtension = TEXT(".ccreplay");
FString UCrowdReplaySubsystem::ReplayDirectoryOverride;

UCrowdReplaySubsystem* UCrowdReplaySubsystem::Get(const UWorld* World) {
	return World ? World->GetSubsystem<UCrowdReplaySubsystem>() : nullptr;
}

bool UCrowdReplaySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UCrowdReplaySubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdReplaySubsystem, STATGROUP_Tickables);
}

void UCrowdReplaySubsystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);
	RegisterTrack(MakeShared<FLiftReplayTrack>(InWorld));
	ResetRecording();
}

void UCrowdReplaySubsystem::Deinitialize() {
	Tracks.Reset();
	Preview = nullptr;
	Super::Deinitialize();
}

void UCrowdReplaySubsystem::RegisterTrack(const TSharedRef<IReplayTrack>& Track) {
	Tracks.AddUnique(Track);
	Tracks.StableSort([](const TSharedRef<IReplayTrack>& A, const TSharedRef<IReplayTrack>& B) { return A->GetOrder() < B->GetOrder(); });
	Track->Reset(GetSimTimeNow());
}

void UCrowdReplaySubsystem::UnregisterTrack(const TSharedRef<IReplayTrack>& Track) {
	Tracks.Remove(Track);
}

double UCrowdReplaySubsystem::GetSimTimeNow() const {
	const UWorld* World = GetWorld();
	return World ? Clock.WorldToSim(World->GetTimeSeconds()) : 0.0;
}

void UCrowdReplaySubsystem::ResetRecording() {
	DestroyPreview();
	if (bScrubbing || bUnhideOnPlay) {
		SetLiveCrowdHidden(false);
	}
	StopScrubbing();
	StopGuiding();
	bUnhideOnPlay = false;
	bLiveCrowdStale = false;
	AgentTrack.Reset();

	const UWorld* World = GetWorld();
	Clock.RebaseAt(World ? World->GetTimeSeconds() : 0.0, 0.0);
	StartTime = EndTime = HeadTime = 0.0;
	++RecordingRevision;
	TimeSinceSample = TNumericLimits<float>::Max();	// Sample on the first unpaused frame
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->Reset(0.0);
	}
}

void UCrowdReplaySubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);

	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay()) {
		return;
	}
	if (World->IsPaused()) {
		AdvancePlayback(FApp::GetDeltaTime());	// Real time: the world's delta stops while paused
		return;
	}

	// Something unpaused while scrubbing (Play normally resumes through PlayFromHead): the head becomes live
	if (bScrubbing) {
		FString Message;
		RestoreAtHead(Message, CanKeepFuture());
	}
	// The crowd was replaced: Mass draws it from the frame after the first one seen running (whichever order the
	// tickables run in, that frame's world tick may still have been paused)
	if (bUnhideOnPlay) {
		if (UnhideAfterFrame == 0) {
			UnhideAfterFrame = GFrameCounter;
		} else if (GFrameCounter > UnhideAfterFrame) {
			bUnhideOnPlay = false;
			DestroyPreview();
			SetLiveCrowdHidden(false);
		}
	}
	// A guided run plays out what's recorded already; recording goes on once it has handed over
	if (bGuiding) {
		AdvanceGuidedRun(DeltaTime);
	} else {
		Record(DeltaTime, false);
	}
}

double UCrowdReplaySubsystem::GetHeadTime() const {
	if (bScrubbing) {
		return HeadTime;
	}
	return bGuiding ? FMath::Min(GetSimTimeNow(), EndTime) : EndTime;
}

void UCrowdReplaySubsystem::Record(float DeltaTime, bool bForce) {
	const double Now = GetSimTimeNow();
	TimeSinceSample += DeltaTime;
	const float SampleInterval = 1.f / FMath::Max(UCrowdReplaySettings::Get()->AgentSampleRate, 1.f);
	if ((bForce || TimeSinceSample >= SampleInterval) && SampleAgents(Now)) {
		TimeSinceSample = 0.f;
	}
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->Record(Now, DeltaTime, bForce);
	}
	EndTime = FMath::Max(EndTime, Now);
	TrimToCap();
}

bool UCrowdReplaySubsystem::SampleAgents(double Time) {
	UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	if (!EntitySubsystem || EntitySubsystem->GetEntityManager().IsProcessing()) {
		return false;
	}
	if (!AgentTrack.IsEmpty() && Time <= AgentTrack.GetEndTime()) {
		return true;	// Already sampled at this moment (paused since)
	}
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

	AgentTrack.BeginSample(Time);

	// Waypoints and step lists looked up once per sample, not per agent (path names allocate)
	TMap<const AActor*, int32> PointOfActor;
	auto PointRefOf = [this, &PointOfActor](const AActor* Actor) {
		const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actor);
		if (!Waypoint) {
			return int32(INDEX_NONE);
		}
		if (const int32* Found = PointOfActor.Find(Waypoint)) {
			return *Found;
		}
		const int32 Ref = AgentTrack.AddPoint(CrowdReplay::PathOf(Waypoint->GetRegisteredClass()), Waypoint->GetWaypointName());
		PointOfActor.Add(Waypoint, Ref);
		return Ref;
	};
	TMap<const FControllerStorageFragment*, int32> StepListOfStorage;
	TArray<TPair<int32, FMassEntityHandle>> NewAgents;
	const UCrowdLiftSubsystem* Lifts = GetWorld()->GetSubsystem<UCrowdLiftSubsystem>();

	FMassEntityQuery Query;
	Query.Initialize(EntityManager.AsShared());
	Query.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddConstSharedRequirement<FControllerStorageFragment>(EMassFragmentPresence::All);

	FMassExecutionContext Context = EntityManager.CreateExecutionContext(0.f);
	Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
		const TConstArrayView<FCrowdAgentFragment> Crowds = Chunk.GetFragmentView<FCrowdAgentFragment>();
		const TConstArrayView<FTransformFragment> Transforms = Chunk.GetFragmentView<FTransformFragment>();
		const TConstArrayView<FControllerIndexFragment> Indices = Chunk.GetFragmentView<FControllerIndexFragment>();
		const FControllerStorageFragment* Storage = Chunk.GetConstSharedFragmentPtr<FControllerStorageFragment>();

		for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
			const FMassEntityHandle Handle = Chunk.GetEntity(Index);
			const FTransform& Transform = Transforms[Index].GetTransform();
			const FCrowdAgentFragment& Crowd = Crowds[Index];
			AgentTrack.SetOriginIfUnset(Transform.GetLocation());

			int32 AgentIndex = AgentTrack.FindLiveAgent(Handle);
			if (AgentIndex == INDEX_NONE) {
				FReplayAgent Agent;
				Agent.Personality = Crowd.Personality;
				// By id (a library copy; a rename keeps it), with the name and colour for a stand-in if it's deleted since
				const UCrowdPersonalityProfile* Profile = Crowd.PersonalityProfile.Get();
				if (Profile) {
					Agent.ProfileRef = AgentTrack.AddString(Profile->IsLibraryCopy() ? Profile->Id.ToString(EGuidFormats::DigitsWithHyphens)
						: CrowdReplay::PathOf(Profile));
					Agent.ProfileNameRef = AgentTrack.AddString(Profile->GetDisplayName());
					Agent.ProfileColor = Profile->DebugColor.ToFColor(true);
				}
				if (Storage) {
					int32* StepList = StepListOfStorage.Find(Storage);
					if (!StepList) {
						StepList = &StepListOfStorage.Add(Storage, AgentTrack.AddStepList(FReplayStepList::FromEntries(Storage->ControllerList)));
					}
					Agent.StepListRef = *StepList;
				}
				AgentIndex = AgentTrack.AddAgent(MoveTemp(Agent), Handle);
				NewAgents.Emplace(AgentIndex, Handle);
			}

			AgentTrack.AddPose(AgentIndex, FReplayPose::Encode(Transform.GetLocation(), Transform.Rotator().Yaw, AgentTrack.GetOrigin()));

			// What restoring the agent needs to know beyond its pose (applied back in RestoreAtHead)
			FReplayAgentState State;
			State.Time = Time;
			State.StepIndex = Indices[Index].Index;
			State.WaypointRef = PointRefOf(Crowd.TargetWaypoint.Get());
			State.Destination = FVector3f(Crowd.Destination);
			State.bWander = Crowd.bWander;
			State.bArrivedInCrowd = Crowd.bArrivedInCrowd;
			State.bLastWalkFailed = Crowd.bLastWalkFailed;
			State.DecisionSeed = Crowd.DecisionSeed;
			// In a lift's cabin: recorded as getting out where it is going (see FReplayAgentState::bAboardLift)
			FVector LiftExit;
			if (Lifts && Lifts->GetRiderExit(Handle, LiftExit)) {
				State.bAboardLift = true;
				State.LiftExit = FVector3f(LiftExit);
			}
			AgentTrack.AddState(AgentIndex, State);
		}
	});
	AgentTrack.FinishSample();

	// Spawners: which one each new agent came from (only spawners know), and every spawner's batch timer
	TMap<FMassEntityHandle, const ASpawnerWaypoint*> SpawnerOfAgent;
	for (TActorIterator<ASpawnerWaypoint> It(GetWorld()); It; ++It) {
		if (!It->IsWaypointRegistered()) {
			continue;
		}
		const FSpawnTimerState Timer = It->GetSpawnTimerState();
		AgentTrack.AddSpawnerTimer({ Time, PointRefOf(*It), Timer.InternalTimer, Timer.CurrentSpawnDelay, Timer.RandomSeed });
		if (!NewAgents.IsEmpty()) {
			for (const FMassEntityHandle Handle : It->GetSpawnedAgents()) {
				SpawnerOfAgent.Add(Handle, *It);
			}
		}
	}
	for (const TPair<int32, FMassEntityHandle>& New : NewAgents) {
		if (const ASpawnerWaypoint* const* Spawner = SpawnerOfAgent.Find(New.Value)) {
			const int32 ConfigRef = (*Spawner)->entityConfig ? AgentTrack.AddString(CrowdReplay::PathOf((*Spawner)->entityConfig)) : INDEX_NONE;
			AgentTrack.SetAgentSource(New.Key, PointRefOf(*Spawner), ConfigRef);
		}
	}
	return true;
}

void UCrowdReplaySubsystem::TrimToCap() {
	const double Cap = FMath::Max(UCrowdReplaySettings::Get()->MaxRecordedMinutes, 1.f) * 60.0;
	if (EndTime - StartTime <= Cap + CrowdReplay::TrimSlack) {
		return;
	}
	const double Cut = EndTime - Cap;
	AgentTrack.TrimBefore(Cut);
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->TrimBefore(Cut);
	}
	StartTime = Cut;	// What's left is unchanged: no new revision (sources see GetBaseSample go up)
}

void UCrowdReplaySubsystem::BeginScrub() {
	if (bScrubbing) {
		return;
	}
	if (UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>(); Simulation && !Simulation->IsPaused()) {
		Simulation->SetPaused(true);
	}
	const double LiveTime = GetHeadTime();
	const bool bWasGuiding = bGuiding;
	if (bWasGuiding) {
		// The live crowd is behind the recording's end, which is already recorded: Live makes the end's crowd again
		StopGuiding();
		bLiveCrowdStale = true;
	} else if (!bLiveCrowdStale) {
		// What changed since the last sample (e.g. edits made while paused), so Live comes back to it
		Record(0.f, true);
	}
	// Not guided: the world shows the end, as just recorded
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->BeginScrub(bWasGuiding ? LiveTime : EndTime, !bWasGuiding);
	}
	bScrubbing = true;
	HeadTime = FMath::Min(LiveTime, EndTime);
	SetLiveCrowdHidden(true);
	EnsurePreview();
	UpdatePreview();
}

void UCrowdReplaySubsystem::Seek(double Time) {
	BeginScrub();
	HeadTime = FMath::Clamp(Time, StartTime, EndTime);
	UpdatePreview();
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->Seek(HeadTime);
		// It removed spawners or waypoints the hidden live crowd used (a spawner takes its agents with it)
		bLiveCrowdStale |= Track->HasSeekDisturbedSimulation();
	}
}

void UCrowdReplaySubsystem::SettleSeek() {
	if (!bScrubbing) {
		return;
	}
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->Settle(HeadTime);
	}
}

void UCrowdReplaySubsystem::StartPlayback() {
	if (bPlayingBack || EndTime <= StartTime) {
		return;	// Playing already, or nothing recorded yet
	}
	// From the start when there's nothing left to play (also when live: the head is the end)
	Seek(GetHeadTime() >= EndTime ? StartTime : GetHeadTime());
	bPlayingBack = true;
}

void UCrowdReplaySubsystem::StopPlayback(bool bSettleTracks) {
	if (!bPlayingBack) {
		return;
	}
	bPlayingBack = false;
	if (bSettleTracks) {
		SettleSeek();
	}
}

void UCrowdReplaySubsystem::AdvancePlayback(double RealSeconds) {
	if (!bPlayingBack || !bScrubbing) {
		return;
	}
	// At the speed asked for: seeking isn't simulating, so it needn't be held back on slow frames as the live run is
	const UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>();
	const double Speed = Simulation ? Simulation->GetSpeed() : 1.0;
	const double Time = FMath::Min(HeadTime + FMath::Min(RealSeconds, MaxPlaybackStep) * Speed, EndTime);
	Seek(Time);
	if (Time >= EndTime) {
		StopPlayback();
	}
}

bool UCrowdReplaySubsystem::PlayFromHead(FString& OutMessage) {
	if (bScrubbing && !RestoreAtHead(OutMessage, CanKeepFuture())) {
		return false;
	}
	if (UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>()) {
		Simulation->SetPaused(false);
	}
	return true;
}

bool UCrowdReplaySubsystem::ReturnToLive(FString& OutMessage) {
	if (!bScrubbing) {
		return true;
	}
	if (bLiveCrowdStale) {
		// The hidden crowd isn't the end's any more: the end becomes live, from the recording
		Seek(EndTime);
		return RestoreAtHead(OutMessage, false);
	}
	// The live crowd was only hidden: show it again, and put the tracks back to the end
	HeadTime = EndTime;
	UpdatePreview();
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->Seek(EndTime);
	}
	// Only what a seek changed is rebuilt (e.g. the heatmaps' own cumulative map counts more: pawns, the time trimmed off)
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->Settle(EndTime);
	}
	StopScrubbing();
	// Just resumed while paused: Mass hasn't drawn the new crowd yet, so the preview stands in until it runs (Tick)
	if (!bUnhideOnPlay) {
		DestroyPreview();
		SetLiveCrowdHidden(false);
	}
	OutMessage.Reset();
	return true;
}

FString UCrowdReplaySubsystem::GetSeekWarning() const {
	TArray<FString> Warnings;
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		FString Warning = Track->GetSeekWarning();
		if (!Warning.IsEmpty()) {
			Warnings.Add(MoveTemp(Warning));
		}
	}
	return FString::Join(Warnings, TEXT("\n"));
}

// Timeline markers

void UCrowdReplaySubsystem::SetMarkers(FName Source, TArray<FReplayTimelineMarker>&& InMarkers) {
	if (const TArray<FReplayTimelineMarker>* Shown = Markers.Find(Source); Shown && *Shown == InMarkers) {
		return;
	}
	Markers.Add(Source, MoveTemp(InMarkers));
}

void UCrowdReplaySubsystem::ClearMarkers(FName Source) {
	Markers.Remove(Source);
}

UMassEntityConfigAsset* UCrowdReplaySubsystem::ResolveConfig(const FReplayAgent& Agent) {
	if (const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(ResolvePoint(Agent.SpawnerRef)); Spawner && Spawner->entityConfig) {
		return Spawner->entityConfig;
	}
	const FString& Path = AgentTrack.GetString(Agent.ConfigRef);
	return Path.IsEmpty() ? nullptr : Cast<UMassEntityConfigAsset>(FSoftObjectPath(Path).TryLoad());
}

AActor* UCrowdReplaySubsystem::ResolvePoint(int32 PointRef) {
	const FReplayPointKey* Key = AgentTrack.GetPoint(PointRef);
	const UWaypointHandlerSubsystem* Waypoints = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>();
	if (!Key || !Waypoints) {
		return nullptr;
	}
	if (const TWeakObjectPtr<AActor>* Cached = ResolvedPoints.Find(PointRef)) {
		return Cached->Get();
	}
	// Saved class paths follow [CoreRedirects], like the steps
	const UClass* Class = FControllerEntryPaths::LoadRedirectedClass(AgentTrack.GetString(Key->ClassRef));
	AActor* Actor = Class ? Waypoints->GetWaypointByName(Class, AgentTrack.GetString(Key->NameRef)) : nullptr;
	ResolvedPoints.Add(PointRef, Actor);
	return Actor;
}

bool UCrowdReplaySubsystem::DestroyLiveCrowd() {
	UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	if (!EntitySubsystem) {
		return true;
	}
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
	if (EntityManager.IsProcessing()) {
		return false;
	}
	TArray<FMassEntityHandle> Handles;
	FMassEntityQuery Query;
	Query.Initialize(EntityManager.AsShared());
	Query.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadOnly);
	FMassExecutionContext Context = EntityManager.CreateExecutionContext(0.f);
	Query.ForEachEntityChunk(Context, [&Handles](FMassExecutionContext& Chunk) {
		Handles.Append(Chunk.GetEntities().GetData(), Chunk.GetNumEntities());
	});
	if (!Handles.IsEmpty()) {
		EntityManager.BatchDestroyEntities(Handles);
	}
	if (UWaypointHandlerSubsystem* Waypoints = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>()) {
		Waypoints->ForgetDestroyedAgents();
	}
	return true;
}

bool UCrowdReplaySubsystem::CanKeepFuture() const {
	// Edited at the head: what was recorded after it didn't have that edit
	return HeadTime < EndTime - UE_KINDA_SMALL_NUMBER && TracksMatchRecordingAt(HeadTime);
}

bool UCrowdReplaySubsystem::TracksMatchRecordingAt(double Time) const {
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		if (!Track->MatchesRecordingAt(Time)) {
			return false;
		}
	}
	return true;
}

void UCrowdReplaySubsystem::BranchRecordingAt(double Time, TConstArrayView<FReplayAgentAtTime> Resumed, TConstArrayView<FMassEntityHandle> Handles) {
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->Truncate(Time);
	}
	AgentTrack.Truncate(Time);
	AgentTrack.RestoreAt(Time, Resumed, Handles);
	const double OldEnd = EndTime;
	EndTime = Time;
	TimeSinceSample = 0.f;
	// Samples at or before Time are kept as they were: no new revision (sources see the indices after it change times)
	if (Time < OldEnd - UE_KINDA_SMALL_NUMBER) {
		OnRecordingCut.Broadcast(OldEnd, Time);
	}
}

bool UCrowdReplaySubsystem::RestoreAtHead(FString& OutMessage, bool bKeepFuture) {
	UWorld* World = GetWorld();
	UMassSpawnerSubsystem* SpawnerSubsystem = World->GetSubsystem<UMassSpawnerSubsystem>();
	if (!SpawnerSubsystem) {
		OutMessage = TEXT("No Mass in this world");
		return false;
	}
	FMassEntityManager& EntityManager = SpawnerSubsystem->GetEntityManagerChecked();
	if (EntityManager.IsProcessing()) {
		OutMessage = TEXT("Can't resume while the crowd is being simulated, try again");
		return false;
	}

	const double Time = HeadTime;
	// Before truncating: which agents were alive at the head, between the samples around it
	TArray<FReplayAgentAtTime> Resumed;
	AgentTrack.GetAgentsAt(Time, Resumed);
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->Settle(Time);
	}
	DestroyLiveCrowd();
	StopGuiding();

	// Spawners carry on with their timers and random streams as they were, so their next batches are the same again
	RestoreSpawnerTimers(Time, Time);

	TArray<FMassEntityHandle> Handles;
	int32 Lost = 0;
	const int32 Made = SpawnRecordedAgents(Resumed, Handles, Lost);

	if (bKeepFuture) {
		// The rest of the recording is played out by the live crowd (AdvanceGuidedRun) until its end
		bGuiding = true;
		for (int32 Index = 0; Index < Resumed.Num(); ++Index) {
			FGuidedAgent& Agent = GuidedAgents.Add(Resumed[Index].AgentIndex);
			Agent.Handle = Handles[Index];
			Agent.bNotMade = !Handles[Index].IsSet();
		}
		FollowTime = Time;
		TimeSinceFollow = 0.f;
		TimeSinceSample = 0.f;
		if (UCrowdSimulationSubsystem* Simulation = World->GetSubsystem<UCrowdSimulationSubsystem>()) {
			Simulation->SetSpawningHeld(true);	// Births come from the recording
		}
	} else {
		// The tracks' world is already at the head (Seek), including any edits made there since: that's where it goes on from
		BranchRecordingAt(Time, Resumed, Handles);
	}
	Clock.RebaseAt(World->GetTimeSeconds(), Time);
	HeadTime = Time;
	StopScrubbing();
	bLiveCrowdStale = false;

	// Mass draws the new agents (and stops drawing the removed ones) only once it runs: until then the preview stands in
	bUnhideOnPlay = true;
	UnhideAfterFrame = 0;

	OutMessage = FString::Printf(TEXT("Resumed from %.1f s with %d agents"), Time, Made);
	if (bKeepFuture) {
		OutMessage += FString::Printf(TEXT(", following the recording to %.1f s"), EndTime);
	}
	if (Lost > 0) {
		OutMessage += FString::Printf(TEXT(" (%d couldn't be brought back: their spawner or steps are gone)"), Lost);
	}
	return true;
}

void UCrowdReplaySubsystem::RestoreSpawnerTimers(double Time, double Now) {
	for (TActorIterator<ASpawnerWaypoint> It(GetWorld()); It; ++It) {
		if (It->IsWaypointRegistered()) {
			const int32 SpawnerRef = AgentTrack.AddPoint(CrowdReplay::PathOf(It->GetRegisteredClass()), It->GetWaypointName());
			if (const FReplaySpawnerTimer* Timer = AgentTrack.FindSpawnerTimer(SpawnerRef, Time)) {
				// Recorded at the sample at or before Time: its timer has run on since, up to Now
				const float SinceSample = float(FMath::Max(Now - Timer->Time, 0.0));
				It->SetSpawnTimerState({ Timer->InternalTimer + SinceSample, Timer->CurrentSpawnDelay, Timer->RandomSeed, Timer->bHasSeed });
			}
		}
	}
}

int32 UCrowdReplaySubsystem::SpawnRecordedAgents(TConstArrayView<FReplayAgentAtTime> Resumed, TArray<FMassEntityHandle>& Handles, int32& Lost) {
	UWorld* World = GetWorld();
	UMassSpawnerSubsystem* SpawnerSubsystem = World->GetSubsystem<UMassSpawnerSubsystem>();
	UWaypointHandlerSubsystem* Waypoints = World->GetSubsystem<UWaypointHandlerSubsystem>();
	Handles.Init(FMassEntityHandle(), Resumed.Num());
	Lost = 0;
	if (!SpawnerSubsystem) {
		return 0;
	}
	FMassEntityManager& EntityManager = SpawnerSubsystem->GetEntityManagerChecked();
	ResolvedPoints.Reset();

	// Agents made again in groups that share a config, steps, spawner and profile, as their spawner made them
	TConstArrayView<FReplayAgent> Recorded = AgentTrack.GetAgents();
	TMap<CrowdReplay::FRestoreGroup, TArray<int32>> Groups;
	for (int32 Index = 0; Index < Resumed.Num(); ++Index) {
		const FReplayAgent& Agent = Recorded[Resumed[Index].AgentIndex];
		Groups.FindOrAdd({ Agent.ConfigRef, Agent.StepListRef, Agent.SpawnerRef, Agent.ProfileRef }).Add(Index);
	}

	int32 Made = 0;
	for (TPair<CrowdReplay::FRestoreGroup, TArray<int32>>& Group : Groups) {
		const FReplayAgent& First = Recorded[Resumed[Group.Value[0]].AgentIndex];
		UMassEntityConfigAsset* Config = ResolveConfig(First);
		const FReplayStepList* StepList = AgentTrack.GetStepList(First.StepListRef);
		TArray<FControllerEntry> Steps;
		if (!Config || !StepList || !StepList->ToEntries(Steps) || Steps.IsEmpty()) {
			Lost += Group.Value.Num();
			continue;
		}
		// Agents on their End step would despawn on their first frame anyway
		Group.Value.RemoveAll([&Resumed, &Steps](int32 Index) {
			const FReplayAgentState* State = Resumed[Index].State;
			const int32 Step = State ? State->StepIndex : 0;
			return Steps.IsValidIndex(Step) && Steps[Step].IsStep<FControllerEndFragment>();
		});
		if (Group.Value.IsEmpty()) {
			continue;
		}

		TArray<FMassEntityHandle> NewHandles;
		SpawnerSubsystem->SpawnEntities(Config->GetOrCreateEntityTemplate(*World), Group.Value.Num(), NewHandles);
		ASpawnerWaypoint::InitAgentSteps(EntityManager, NewHandles, Steps);
		UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(World);
		const UCrowdPersonalityProfile* Profile = nullptr;
		if (Library && First.ProfileRef != INDEX_NONE) {
			const FString Name = First.ProfileNameRef != INDEX_NONE ? AgentTrack.GetString(First.ProfileNameRef) : FString();
			Profile = CrowdReplay::ResolveRecordedProfile(*Library, AgentTrack.GetString(First.ProfileRef), Name, FLinearColor(First.ProfileColor));
		}

		for (int32 Member = 0; Member < NewHandles.Num() && Member < Group.Value.Num(); ++Member) {
			const FMassEntityHandle Handle = NewHandles[Member];
			const FReplayAgentAtTime& At = Resumed[Group.Value[Member]];
			const FReplayAgent& Agent = Recorded[At.AgentIndex];
			Handles[Group.Value[Member]] = Handle;
			++Made;

			FMassEntityView View = FMassEntityView::TryMakeView(EntityManager, Handle);
			if (!View.IsValid()) {
				continue;
			}
			FTransform Placed = CrowdReplay::AgentTransform(At);
			// It was in a cabin: it stands where the lift would have let it out
			if (At.State && At.State->bAboardLift) Placed.SetLocation(FVector(At.State->LiftExit));
			ASpawnerWaypoint::PlaceAgent(View, Placed, *World);
			if (FControllerIndexFragment* StepIndex = View.GetFragmentDataPtr<FControllerIndexFragment>()) {
				StepIndex->Index = At.State ? At.State->StepIndex : 0;
			}
			// The fields SampleAgents records in FReplayAgentState, put back
			if (FCrowdAgentFragment* Crowd = View.GetFragmentDataPtr<FCrowdAgentFragment>()) {
				Crowd->Personality = Agent.Personality;
				Crowd->PersonalityProfile = Profile;
				CrowdAvoidance::ApplyPersonalSpace(View, Crowd->Personality, *World);
				// Its random stream as at its last decision point: the StateTree starts again from its root, so it makes
				// the same choices from there as it did (a file from before seeds were recorded: a fresh one)
				Crowd->SeedRandom(At.State && At.State->bHasSeed ? At.State->DecisionSeed : FMath::Rand32());
				if (At.State) {
					Crowd->Destination = FVector(At.State->Destination);
					Crowd->bWander = At.State->bWander;
					Crowd->bArrivedInCrowd = At.State->bArrivedInCrowd;
					Crowd->bLastWalkFailed = At.State->bLastWalkFailed;
					// Claim Waypoint keeps a target it already has, so the agent goes on to the same waypoint
					if (AActor* Target = ResolvePoint(At.State->WaypointRef)) {
						Crowd->TargetWaypoint = Target;
						if (Waypoints) {
							Waypoints->AddAgentToWaypoint(Target, Handle);
						}
					}
				}
			}
		}
		if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(ResolvePoint(First.SpawnerRef))) {
			Spawner->AdoptAgents(NewHandles);
		}
	}
	ResolvedPoints.Reset();
	return Made;
}

// Guided run

void UCrowdReplaySubsystem::AdvanceGuidedRun(float DeltaSeconds) {
	if (!bGuiding) {
		return;
	}
	const UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	if (EntitySubsystem && EntitySubsystem->GetEntityManager().IsProcessing()) {
		return;
	}
	const double Now = GetSimTimeNow();

	// The layout as recorded, unless the user changed it since the last time it was put so: then the rest of the
	// recording no longer applies, and the free run goes on from the last moment it was followed, with the edit
	TimeSinceFollow += DeltaSeconds;
	if (TimeSinceFollow >= UCrowdReplaySettings::Get()->LayoutSampleInterval || Now >= EndTime) {
		TimeSinceFollow = 0.f;
		if (!TracksMatchRecordingAt(FollowTime)) {
			FinishGuidedRun(FollowTime);
			return;
		}
		FollowTime = FMath::Min(Now, EndTime);
		if (!TracksMatchRecordingAt(FollowTime)) {
			OnGuidedLayoutChanging.Broadcast();
			for (const TSharedRef<IReplayTrack>& Track : Tracks) {
				Track->Seek(FollowTime);
			}
			ResolvedPoints.Reset();	// The seek may have made waypoints again
		}
	}

	// At the end: its last births and removals too, then the free run takes over from those agents
	CorrectAgents(FMath::Min(Now, EndTime), DeltaSeconds);
	if (Now >= EndTime) {
		FinishGuidedRun(EndTime);
	}
}

void UCrowdReplaySubsystem::CorrectAgents(double Time, float DeltaSeconds) {
	UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	if (!EntitySubsystem) {
		return;
	}
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
	// The share of the distance to the recorded position closed this frame: half of it every GuidedCorrectionTime
	const double Pull = 1.0 - FMath::Pow(0.5, DeltaSeconds / FMath::Max(UCrowdReplaySettings::Get()->GuidedCorrectionTime, UE_KINDA_SMALL_NUMBER));

	TArray<FReplayAgentAtTime> Recorded;
	AgentTrack.GetAgentsAt(Time, Recorded);
	TSet<int32> Alive;
	Alive.Reserve(Recorded.Num());
	TArray<FReplayAgentAtTime> ToMake;
	TArray<FMassEntityHandle> ToDestroy;
	for (const FReplayAgentAtTime& At : Recorded) {
		Alive.Add(At.AgentIndex);
		FGuidedAgent* Live = GuidedAgents.Find(At.AgentIndex);
		if (!Live) {
			ToMake.Add(At);	// Born now in the recording
			continue;
		}
		FTransformFragment* Transform = nullptr;
		FVector Error = FVector::ZeroVector;
		switch (ClassifyGuidedAgent(EntityManager, At, *Live, Time, Transform, Error)) {
		case EGuidedFix::Pull:
			Transform->GetMutableTransform().AddToTranslation(Error * Pull);
			break;
		case EGuidedFix::Make:
			if (EntityManager.IsEntityValid(Live->Handle)) {
				ToDestroy.Add(Live->Handle);
			}
			ToMake.Add(At);
			break;
		case EGuidedFix::None:
			break;
		}
	}

	// Gone in the recording; then the ones made again, after their old entities are forgotten
	TakeGuidedAgentsNotIn(Alive, ToDestroy);
	DestroyAgents(ToDestroy);
	MakeGuidedAgents(ToMake);
}

UCrowdReplaySubsystem::EGuidedFix UCrowdReplaySubsystem::ClassifyGuidedAgent(FMassEntityManager& EntityManager, const FReplayAgentAtTime& At,
	FGuidedAgent& Live, double Time, FTransformFragment*& OutTransform, FVector& OutError) {
	if (Live.bNotMade) {
		return EGuidedFix::None;
	}
	const UCrowdReplaySettings* Settings = UCrowdReplaySettings::Get();
	bool bDiffers = true;	// Despawned before the recording has it gone, unless found below
	if (EntityManager.IsEntityValid(Live.Handle)) {
		FMassEntityView View(EntityManager, Live.Handle);
		OutTransform = View.GetFragmentDataPtr<FTransformFragment>();
		if (!OutTransform) {
			return EGuidedFix::None;
		}
		// Only across the floor: the height is the navmesh's (UCrowdGroundProcessor)
		OutError = At.Location - OutTransform->GetTransform().GetLocation();
		OutError.Z = 0.0;
		if (OutError.SizeSquared() > FMath::Square(Settings->GuidedRebuildDistance)) {
			return EGuidedFix::Make;
		}
		const FCrowdAgentFragment* Crowd = View.GetFragmentDataPtr<FCrowdAgentFragment>();
		const FControllerIndexFragment* StepIndex = View.GetFragmentDataPtr<FControllerIndexFragment>();
		bDiffers = At.State && Crowd && StepIndex
			&& (StepIndex->Index != At.State->StepIndex || Crowd->TargetWaypoint.Get() != ResolvePoint(At.State->WaypointRef));
	}

	// Differing from the recording is put right once it has lasted GuidedStateGrace: an agent a moment early or late at
	// a waypoint catches up by itself
	if (!bDiffers) {
		Live.MismatchSince = -1.0;
	} else if (Live.MismatchSince < 0.0) {
		Live.MismatchSince = Time;
	}
	if (bDiffers && Time - Live.MismatchSince >= Settings->GuidedStateGrace) {
		return EGuidedFix::Make;
	}
	return OutTransform ? EGuidedFix::Pull : EGuidedFix::None;
}

void UCrowdReplaySubsystem::TakeGuidedAgentsNotIn(const TSet<int32>& Kept, TArray<FMassEntityHandle>& OutLive) {
	const UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	for (auto It = GuidedAgents.CreateIterator(); It; ++It) {
		if (!Kept.Contains(It.Key())) {
			if (EntitySubsystem && EntitySubsystem->GetEntityManager().IsEntityValid(It.Value().Handle)) {
				OutLive.Add(It.Value().Handle);
			}
			It.RemoveCurrent();
		}
	}
}

void UCrowdReplaySubsystem::MakeGuidedAgents(TConstArrayView<FReplayAgentAtTime> ToMake) {
	if (ToMake.IsEmpty()) {
		return;
	}
	// Born, or made again as recorded (the StateTree starts from its root, on the recorded step and target)
	TArray<FMassEntityHandle> Handles;
	int32 Lost = 0;
	SpawnRecordedAgents(ToMake, Handles, Lost);
	for (int32 Index = 0; Index < ToMake.Num(); ++Index) {
		FGuidedAgent& Agent = GuidedAgents.FindOrAdd(ToMake[Index].AgentIndex);
		Agent.Handle = Handles[Index];
		Agent.MismatchSince = -1.0;
		Agent.bNotMade = !Handles[Index].IsSet();	// Not tried again
	}
	if (Lost > 0) {
		UE_LOG(LogCrowdReplay, Warning, TEXT("Following the recording: %d agents couldn't be made, their spawner or steps are gone"), Lost);
	}
}

void UCrowdReplaySubsystem::DestroyAgents(TConstArrayView<FMassEntityHandle> Handles) {
	UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	if (Handles.IsEmpty() || !EntitySubsystem) {
		return;
	}
	EntitySubsystem->GetMutableEntityManager().BatchDestroyEntities(Handles);
	if (UWaypointHandlerSubsystem* Waypoints = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>()) {
		Waypoints->ForgetDestroyedAgents();
	}
}

void UCrowdReplaySubsystem::FinishGuidedRun(double Time) {
	const UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();

	// The recorded agents at Time carry on as their live entities, so the recording goes on with them
	TArray<FReplayAgentAtTime> Resumed;
	AgentTrack.GetAgentsAt(Time, Resumed);
	TArray<FMassEntityHandle> Handles;
	Handles.Init(FMassEntityHandle(), Resumed.Num());
	TSet<int32> Kept;
	for (int32 Index = 0; Index < Resumed.Num(); ++Index) {
		Kept.Add(Resumed[Index].AgentIndex);
		const FGuidedAgent* Live = GuidedAgents.Find(Resumed[Index].AgentIndex);
		if (Live && EntitySubsystem && EntitySubsystem->GetEntityManager().IsEntityValid(Live->Handle)) {
			Handles[Index] = Live->Handle;
		}
	}
	// Agents made for births after Time (an edit found between two follow steps): their spawners, put back as at Time
	// below, make them again, so they mustn't be there twice
	TArray<FMassEntityHandle> Later;
	TakeGuidedAgentsNotIn(Kept, Later);
	DestroyAgents(Later);

	// Spawners were held: they go on with their timers as recorded, so their next batches are the recorded ones
	RestoreSpawnerTimers(Time, GetSimTimeNow());
	// Nothing after Time when it's the end; the rest of the recording when the layout was edited
	BranchRecordingAt(Time, Resumed, Handles);
	StopGuiding();
}

void UCrowdReplaySubsystem::StopGuiding() {
	if (!bGuiding) {
		return;
	}
	bGuiding = false;
	GuidedAgents.Reset();
	ResolvedPoints.Reset();
	if (UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>()) {
		Simulation->SetSpawningHeld(false);
	}
}

void UCrowdReplaySubsystem::SetLiveCrowdHidden(bool bHidden) {
	// One visualizer actor per representation subsystem holds every Mass agent's instanced meshes
	for (TActorIterator<AMassVisualizer> It(GetWorld()); It; ++It) {
		It->SetActorHiddenInGame(bHidden);
	}
}

void UCrowdReplaySubsystem::GetCrowdDrawingActors(TArray<AActor*>& Out, const AActor* Except) const {
	// The same visualizers SetLiveCrowdHidden hides
	for (TActorIterator<AMassVisualizer> It(GetWorld()); It; ++It) {
		Out.Add(*It);
	}
	for (TActorIterator<AReplayPreviewActor> It(GetWorld()); It; ++It) {
		if (*It != Except) {
			Out.Add(*It);
		}
	}
}

void UCrowdReplaySubsystem::EnsurePreview() {
	if (!IsValid(Preview)) {
		Preview = SpawnPreviewActor(true);
	}
}

AReplayPreviewActor* UCrowdReplaySubsystem::SpawnPreviewActor(bool bWithPreviewMaterial) {
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AReplayPreviewActor* NewPreview = GetWorld()->SpawnActor<AReplayPreviewActor>(Params);
	if (!NewPreview) {
		return nullptr;
	}

	// The agents' own mesh, from the first recorded agent's entity config (all spawners use the project's agent)
	UStaticMesh* Mesh = nullptr;
	FTransform LocalTransform = FTransform::Identity;
	TArray<TObjectPtr<UMaterialInterface>> Materials;
	for (const FReplayAgent& Agent : AgentTrack.GetAgents()) {
		const UMassEntityConfigAsset* Config = ResolveConfig(Agent);
		const UMassVisualizationTrait* Trait = Config ? Cast<UMassVisualizationTrait>(Config->GetConfig().FindTrait(UMassVisualizationTrait::StaticClass())) : nullptr;
		if (!Trait) {
			continue;
		}
		for (const FMassStaticMeshInstanceVisualizationMeshDesc& Desc : Trait->StaticMeshInstanceDesc.Meshes) {
			if (Desc.Mesh) {
				Mesh = Desc.Mesh;
				LocalTransform = Desc.LocalTransform;
				Materials = Desc.MaterialOverrides;
				break;
			}
		}
		if (Trait->StaticMeshInstanceDesc.bUseTransformOffset) {
			LocalTransform = LocalTransform * Trait->StaticMeshInstanceDesc.TransformOffset;
		}
		break;
	}
	ResolvedPoints.Reset();
	const UCrowdReplaySettings* Settings = UCrowdReplaySettings::Get();
	if (!Mesh) {
		Mesh = Settings->PreviewMeshFallback.LoadSynchronous();
	}
	if (!Mesh && !AgentTrack.GetAgents().IsEmpty()) {
		UE_LOG(LogCrowdReplay, Warning, TEXT("No static mesh in the agents' entity config and no PreviewMeshFallback set: the scrubbed crowd isn't drawn"));
	}
	NewPreview->SetMesh(Mesh, LocalTransform, Materials, bWithPreviewMaterial ? Settings->PreviewMaterial.LoadSynchronous() : nullptr);
	return NewPreview;
}

void UCrowdReplaySubsystem::DestroyPreview() {
	if (IsValid(Preview)) {
		Preview->Destroy();
	}
	Preview = nullptr;
}

void UCrowdReplaySubsystem::UpdatePreview() {
	AgentTrack.GetAgentsAt(HeadTime, AgentsAtHead);
	if (!IsValid(Preview)) {
		return;
	}
	TArray<FTransform> Transforms;
	Transforms.Reserve(AgentsAtHead.Num());
	for (const FReplayAgentAtTime& Agent : AgentsAtHead) {
		Transforms.Add(CrowdReplay::AgentTransform(Agent));
	}
	Preview->ShowAgents(Transforms);
}

// Files

FString UCrowdReplaySubsystem::GetReplayDirectory() {
	if (!ReplayDirectoryOverride.IsEmpty()) {
		return ReplayDirectoryOverride;
	}
	// Like named layouts: the project's folder in the editor, the user's in the game (it can't write to its install folder).
	// "CrowdCrush" is the app folder FProjectFiles and FLayoutSaveLoad use too (LayoutEditor, which this plugin can't include)
	return GIsEditor ? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Replays"))
		: FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserSettingsDir()) / TEXT("CrowdCrush/Replays"));
}

void UCrowdReplaySubsystem::SetReplayDirectoryOverride(const FString& Directory) {
	ReplayDirectoryOverride = Directory.IsEmpty() ? FString() : FPaths::ConvertRelativePathToFull(Directory);
}

FString UCrowdReplaySubsystem::CleanReplayName(const FString& Name) {
	FString Clean = FPaths::MakeValidFileName(Name.TrimStartAndEnd());
	while (Clean.EndsWith(TEXT("."))) {
		Clean.LeftChopInline(1);
	}
	return Clean.TrimEnd();
}

FString UCrowdReplaySubsystem::GetReplayFilePath(const FString& Name) {
	return GetReplayDirectory() / (CleanReplayName(Name) + FileExtension);
}

TArray<FString> UCrowdReplaySubsystem::FindSavedReplays() {
	TArray<FString> FileNames;
	IFileManager::Get().FindFiles(FileNames, *(GetReplayDirectory() / (FString(TEXT("*")) + FileExtension)), true, false);
	for (FString& FileName : FileNames) {
		FileName = FPaths::GetBaseFilename(FileName);
	}
	FileNames.Sort();
	return FileNames;
}

bool UCrowdReplaySubsystem::SaveToFile(const FString& FilePath, FString& OutMessage) const {
	if (AgentTrack.IsEmpty()) {
		OutMessage = TEXT("Nothing recorded yet: run the simulation first");
		return false;
	}

	// The payload: the recording's header, the agent track, then each track as a named block of bytes, so a file with
	// a track this build doesn't have still loads. LoadFromFile reads it back field by field: keep both in step
	TArray<uint8> Raw;
	FMemoryWriter Writer(Raw);
	ReplayArchive::SerializeVersion(Writer, RecordingVersion);
	FString Level = GetWorld() ? GetWorld()->GetOutermost()->GetName() : FString();
	double Start = StartTime;
	double End = EndTime;
	Writer << Level << Start << End;
	const_cast<FReplayAgentTrack&>(AgentTrack).Serialize(Writer);
	int32 NumTracks = Tracks.Num();
	Writer << NumTracks;
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		FString Name = Track->GetTrackName().ToString();
		TArray<uint8> Bytes;
		FMemoryWriter TrackWriter(Bytes);
		Track->Serialize(TrackWriter);
		Writer << Name << Bytes;
	}

	int64 RawSize = Raw.Num();
	uint8 bCompressed = 0;
	TArray<uint8> Payload;
	if (UCrowdReplaySettings::Get()->bCompressFiles) {
		int64 Bound = 0;
		if (FCompression::CompressMemoryBound(NAME_Zlib, Bound, RawSize) && Bound < MAX_int32) {
			Payload.SetNumUninitialized(int32(Bound));
			int64 CompressedSize = Bound;
			if (FCompression::CompressMemory(NAME_Zlib, Payload.GetData(), CompressedSize, Raw.GetData(), RawSize)) {
				Payload.SetNum(int32(CompressedSize));
				bCompressed = 1;
			}
		}
	}
	if (!bCompressed) {
		Payload = MoveTemp(Raw);
	}

	TArray<uint8> File;
	FMemoryWriter FileWriter(File);
	uint32 Magic = CrowdReplay::FileMagic;
	int32 Version = CrowdReplay::FileVersion;
	FileWriter << Magic << Version << bCompressed << RawSize;
	FileWriter.Serialize(Payload.GetData(), Payload.Num());

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), true);
	if (!FFileHelper::SaveArrayToFile(File, *FilePath)) {
		OutMessage = FString::Printf(TEXT("Could not write %s"), *FilePath);
		return false;
	}
	OutMessage = FString::Printf(TEXT("Saved %.0f s of replay to %s (%.1f MB)"), EndTime - StartTime, *FPaths::GetCleanFilename(FilePath), File.Num() / (1024.0 * 1024.0));
	return true;
}

bool UCrowdReplaySubsystem::LoadFromFile(const FString& FilePath, FString& OutMessage) {
	const FString FileName = FPaths::GetCleanFilename(FilePath);
	TArray<uint8> File;
	if (!FPaths::FileExists(FilePath) || !FFileHelper::LoadFileToArray(File, *FilePath)) {
		OutMessage = FString::Printf(TEXT("Could not read %s"), *FilePath);
		return false;
	}
	const FString Damaged = FString::Printf(TEXT("%s is damaged, or not a replay this version can read"), *FileName);

	// Header
	FMemoryReader FileReader(File);
	uint32 Magic = 0;
	int32 Version = 0;
	uint8 bCompressed = 0;
	int64 RawSize = 0;
	FileReader << Magic << Version << bCompressed << RawSize;
	if (FileReader.IsError() || Magic != CrowdReplay::FileMagic) {
		OutMessage = FString::Printf(TEXT("%s is not a replay file"), *FileName);
		return false;
	}
	if (Version > CrowdReplay::FileVersion) {
		OutMessage = FString::Printf(TEXT("%s was saved by a newer version"), *FileName);
		return false;
	}

	// Payload
	const int64 PayloadOffset = FileReader.Tell();
	const int64 PayloadSize = File.Num() - PayloadOffset;
	TArray<uint8> Raw;
	if (bCompressed) {
		if (RawSize <= 0 || RawSize >= MAX_int32 || RawSize > PayloadSize * CrowdReplay::MaxCompressionRatio + 1024 * 1024) {
			OutMessage = Damaged;
			return false;
		}
		Raw.SetNumUninitialized(int32(RawSize));
		if (!FCompression::UncompressMemory(NAME_Zlib, Raw.GetData(), RawSize, File.GetData() + PayloadOffset, PayloadSize)) {
			OutMessage = Damaged;
			return false;
		}
	} else {
		Raw.Append(File.GetData() + PayloadOffset, int32(PayloadSize));
	}

	// Everything read and checked before anything is replaced: a bad file leaves the run as it is
	CrowdReplay::FLoadedRecording Loaded;
	FMemoryReader Reader(Raw);
	Reader.ArMaxSerializeSize = Raw.Num();	// No string or array in it can be longer than the data (a damaged length mustn't allocate gigabytes)
	ReplayArchive::SerializeVersion(Reader, RecordingVersion);
	Reader << Loaded.Level << Loaded.StartTime << Loaded.EndTime;
	Loaded.Agents.Serialize(Reader);
	ReplayArchive::SerializeArray(Reader, Loaded.Tracks, 2 * sizeof(int32), [](FArchive& Ar, TPair<FString, TArray<uint8>>& Track) {
		Ar << Track.Key;
		ReplayArchive::SerializeArray(Ar, Track.Value, 1);
	});
	if (Reader.IsError() || Loaded.Agents.IsEmpty() || Loaded.EndTime < Loaded.StartTime) {
		OutMessage = Damaged;
		return false;
	}
	TArray<TPair<TSharedRef<IReplayTrack>, const TArray<uint8>*>> TrackData;
	for (const TPair<FString, TArray<uint8>>& Section : Loaded.Tracks) {
		const TSharedRef<IReplayTrack>* Track = Tracks.FindByPredicate([&Section](const TSharedRef<IReplayTrack>& Candidate) {
			return Candidate->GetTrackName().ToString() == Section.Key;
		});
		if (!Track) {
			UE_LOG(LogCrowdReplay, Warning, TEXT("Replay track %s isn't in this build, left out"), *Section.Key);
		} else if (!(*Track)->CanLoad(Section.Value)) {
			OutMessage = Damaged;
			return false;
		} else {
			TrackData.Emplace(*Track, &Section.Value);
		}
	}
	UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	if (EntitySubsystem && EntitySubsystem->GetEntityManager().IsProcessing()) {
		OutMessage = TEXT("Can't load while the crowd is being simulated, try again");
		return false;
	}

	// The live crowd goes: the file's crowd is shown, and becomes live from wherever Run from Here is pressed
	BeginScrub();
	DestroyLiveCrowd();
	bLiveCrowdStale = true;
	AgentTrack = MoveTemp(Loaded.Agents);
	for (const TPair<TSharedRef<IReplayTrack>, const TArray<uint8>*>& Data : TrackData) {
		FMemoryReader TrackReader(*Data.Value);
		TrackReader.ArMaxSerializeSize = Data.Value->Num();
		Data.Key->Serialize(TrackReader);
	}
	// Tracks the file has nothing for (it is older than they are) forget the run before it
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		if (!TrackData.ContainsByPredicate([&Track](const TPair<TSharedRef<IReplayTrack>, const TArray<uint8>*>& Data) { return Data.Key == Track; })) Track->OnLoadedWithoutSection();
	}
	StartTime = Loaded.StartTime;
	EndTime = Loaded.EndTime;
	Clock.RebaseAt(GetWorld()->GetTimeSeconds(), EndTime);
	++RecordingRevision;
	// The world still shows the run from before the file, not the file's end (e.g. the heatmaps are rebuilt by SettleSeek)
	for (const TSharedRef<IReplayTrack>& Track : Tracks) {
		Track->OnRecordingReplaced();
	}

	DestroyPreview();	// Its mesh comes from the file's agents
	EnsurePreview();
	Seek(EndTime);
	SettleSeek();
	OutMessage = FString::Printf(TEXT("Loaded %.0f s of replay from %s"), EndTime - StartTime, *FileName);
	if (!Loaded.Level.IsEmpty() && Loaded.Level != GetWorld()->GetOutermost()->GetName()) {
		OutMessage += FString::Printf(TEXT(" (recorded in %s: the map's own objects may not match)"), *FPackageName::GetShortName(Loaded.Level));
	}
	return true;
}
