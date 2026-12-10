#include "CrowdZoneSubsystem.h"
#include "CrowdLaneRouting.h"
#include "HAL/IConsoleManager.h"
#include "CrowdZoneInternal.h"
#include "CrowdZoneQueryFilter.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "MassStateTreeTypes.h"
#include "MassSubsystemBase.h"
#include "NavCorridor.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "WaypointHandlerSubsystem.h"
#include "ZoneGraphBuilder.h"
#include "ZoneGraphData.h"
#include "ZoneGraphSettings.h"
#include "ZoneGraphSubsystem.h"
#include "ZoneShapeComponent.h"
#include "Engine/World.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY(LogCrowdZones);

namespace CrowdZonesPerf {
	// Off: zones are never skipped on their box (every agent measured against every zone, as before the box existed), to
	// measure what it saves (profiling)
	TAutoConsoleVariable<bool> CVarZoneBoundsReject(TEXT("crowd.perf.ZoneBoundsReject"), true,
		TEXT("Skip zones an agent can't be in on their box before the precise test (0: always do the precise test, for profiling)"));

	bool PassesBoundsReject(const FCrowdZone& Zone, const FVector& Point, double Reach, double FloorTolerance) {
		return !CVarZoneBoundsReject.GetValueOnAnyThread() || Zone.MayContain(Point, Reach, FloorTolerance);
	}
}

namespace CrowdZones {
	// Marks the lane profiles made here, so their IDs never match a hand-made profile's
	constexpr uint32 ProfileIdTag{ 0xC0DEC0DE };

	// Centre-line points closer than this (cm) to the one before are dropped
	constexpr double MinPointSpacing{ 1. };

	/**
	 * Builds one zone's shape into that zone's data. FZoneGraphBuilder registers shapes only in the editor; its Build
	 * (lane tessellation, links, bounds, the BV-tree lane queries need) works anywhere, so the one shape is handed to it
	 * directly
	 */
	struct FSingleZoneBuilder : FZoneGraphBuilder {
		void BuildShape(UZoneShapeComponent& Shape, AZoneGraphData& Data) {
			ShapeComponents.Reset();
			ShapeComponents.AddDefaulted_GetRef().Component = &Shape;
			Build(Data);
			ShapeComponents.Reset();
		}
	};

	TArray<FZoneLaneProfile>* GetSettingsProfiles() {
		// A protected UPROPERTY of the settings, reached by reflection (ZoneGraph only edits it in the editor)
		const FArrayProperty* Property{ FindFProperty<FArrayProperty>(UZoneGraphSettings::StaticClass(), TEXT("LaneProfiles")) };
		return Property ? Property->ContainerPtrToValuePtr<TArray<FZoneLaneProfile>>(GetMutableDefault<UZoneGraphSettings>()) : nullptr;
	}
}

void UCrowdZoneSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);
	// Mass processors and StateTree tasks that declare it as a dependency (FWalkToDestinationTask::GetDependencies) need
	// its type registered with Mass, or ST_Crowd fails to set up. Game thread only (the default traits)
	UE::Mass::Subsystems::RegisterSubsystemType(Collection, GetClass(), UE::Mass::FSubsystemTypeTraits::Make<UCrowdZoneSubsystem>());
	// Its queues are asked for by agent through the directory (the Queue state)
	if (UCrowdQueueDirectory* Directory{ Collection.InitializeDependency<UCrowdQueueDirectory>() }) Directory->Register(this);
#if WITH_EDITOR
	LaneSettingsChangedHandle = GetMutableDefault<UCrowdLaneSettings>()->OnSettingChanged().AddUObject(this, &UCrowdZoneSubsystem::OnLaneSettingsChanged);
#endif
}

#if WITH_EDITOR
void UCrowdZoneSubsystem::OnLaneSettingsChanged(UObject* Settings, FPropertyChangedEvent& Event) {
	// Lane widths and counts may have changed: every zone is built again (in the next Tick, as any change is). Zones not
	// built yet (NewZones) are already in ChangedZones, from AddCorridor
	for (const TPair<int32, FCrowdZone>& Zone : Zones) ChangedZones.Add(Zone.Key);
	bRoutesChanged = true;
}
#endif

void UCrowdZoneSubsystem::Deinitialize() {
	if (UCrowdQueueDirectory* Directory{ GetWorld() ? GetWorld()->GetSubsystem<UCrowdQueueDirectory>() : nullptr }) Directory->Unregister(this);
#if WITH_EDITOR
	GetMutableDefault<UCrowdLaneSettings>()->OnSettingChanged().Remove(LaneSettingsChangedHandle);
#endif
	// The world is going: its actors with it (their EndPlay unregistered the data). Only the settings need restoring
	Zones.Reset();
	NewZones.Reset();
	ChangedZones.Reset();
	CostSnapshot.Reset();
	PolygonZones.Reset();
	ReplanAgents.Reset();
	Reconsidering.Reset();
	StuckMemory.Reset();
	Waiters.Reset();
	LaneClaims.Reset();
	if (TArray<FZoneLaneProfile>* Profiles{ CrowdZones::GetSettingsProfiles() }) {
		Profiles->RemoveAll([this](const FZoneLaneProfile& Profile) { return AddedProfiles.Contains(Profile.ID); });
	}
	AddedProfiles.Reset();
	Super::Deinitialize();
}

ECrowdQueueLook UCrowdZoneSubsystem::LookAtQueue(FMassEntityHandle Agent, const FCrowdQueueLook& Look) {
	// A queue that doesn't move for the agent's patience isn't worth it: it avoids the zone a while and leaves (Retry, then a new route)
	if (!IsQueuedAtGate(Agent, Look.Location, Look.Patience)) {
		ReportStuck(Agent, Look.Location);
		return ECrowdQueueLook::GiveUp;
	}
	// Another gantry of the bank may get it through sooner (a new route through that one)
	return ChooseOtherGate(Agent, Look.Location, Look.Patience, Look.Speed, Look.BlockedZones) ? ECrowdQueueLook::GoElsewhere : ECrowdQueueLook::Stay;
}

float UCrowdZoneSubsystem::GetKeepClearDistance(const FVector& Point) const {
	float Nearest{ TNumericLimits<float>::Max() };
	if (Zones.IsEmpty()) return Nearest;
	FScopeLock Lock(&FlowLock);
	const float FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || !CrowdZoneFlow::IsLaneOnly(Zone.BuiltSettings)) continue;
		Nearest = FMath::Min(Nearest, CrowdLaneRouting::ClearanceFromStrip(Point, Zone.BuiltCentreLine, Zone.BuiltWidth, FloorTolerance));
	}
	return Nearest;
}

bool UCrowdZoneSubsystem::GetChoicePointAhead(FMassEntityHandle Agent, const FVector& Location, FCrowdChoicePoint& OutPoint, float& OutDistanceCm) const {
	if (!LaneClaims.HasClaims(Agent)) return false;
	const TArray<FCrowdLaneKey> Lanes{ LaneClaims.LanesOf(Agent) };
	FScopeLock Lock(&FlowLock);
	const float FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
	bool bFound{ false };
	float Nearest{ TNumericLimits<float>::Max() };
	int32 NearestZone{ INDEX_NONE };
	for (const FCrowdLaneKey& Lane : Lanes) {
		const FCrowdZone* Zone{ Zones.Find(Lane.ZoneId) };
		if (!Zone || Zone->bRemoved || !CrowdZoneFlow::IsLaneOnly(Zone->BuiltSettings)) continue;
		float AlongShare{ 0.f };
		const float Clear{ CrowdLaneRouting::ClearanceFromStrip(Location, Zone->BuiltCentreLine, Zone->BuiltWidth, FloorTolerance, &AlongShare) };
		// Not in it (or past it: a claim stays until the agent is seen well inside the zone, and then it is gone): its strip is still ahead. A zone with a
		// direction is entered at one end: ahead only while the nearest point is in that half (the start for +1, the end for -1)
		if (Clear <= 0.f || Clear >= Nearest) continue;
		if (CrowdZoneFlow::IsDirectional(Zone->BuiltSettings.Flow) && (Zone->BuiltDirection >= 0 ? AlongShare > 0.5f : AlongShare < 0.5f)) continue;
		Nearest = Clear;
		NearestZone = Lane.ZoneId;
		bFound = true;
	}
	if (!bFound) return false;
	OutPoint = FCrowdChoicePoint::Zone(NearestZone);
	OutDistanceCm = Nearest;
	return true;
}

TStatId UCrowdZoneSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdZoneSubsystem, STATGROUP_Tickables);
}

void UCrowdZoneSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
	DrawCostDebug();
	// The agents waiting for zones keep asking (so a hold lasts while they wait, and an emptied zone turns for them),
	// whatever their own retries are doing
	const double Now{ GetWorld()->GetTimeSeconds() };
	if (Now >= NextWaiterAsk) {
		NextWaiterAsk = Now + UCrowdLaneSettings::Get().Waiting.WaiterAskInterval;
		for (const TPair<FMassEntityHandle, FCrowdZoneWaiters::FWaiter>& Waiter : Waiters.Current(Now)) {
			CheckAccess(Waiter.Value.ZoneId, Waiter.Value.Direction, Waiter.Key, false, Now);
		}
	}
	SwitchAlternatingZones();
	if (ChangedZones.IsEmpty()) return;
	// Mass reads lanes on worker threads while it processes: wait for a tick when it isn't
	const UMassEntitySubsystem* Entities{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() };
	if (Entities && Entities->GetEntityManager().IsProcessing()) return;
	ApplyChanges();
}

void UCrowdZoneSubsystem::ApplyChanges() {
	if (ChangedZones.IsEmpty()) return;
	// Zones made since the last time join the ones routes see (only here, where no route is being planned)
	Zones.Append(MoveTemp(NewZones));
	NewZones.Reset();
	TArray<FMassEntityHandle> ToReplan;
	for (const int32 ZoneId : ChangedZones) {
		FCrowdZone* Zone{ Zones.Find(ZoneId) };
		if (!Zone) continue;
		// Agents whose routes go through it plan again (one on its way to a gantry that turned would walk in against it), and
		// those waiting for it (it may have turned their way)
		TArray<FMassEntityHandle> Affected{ LaneClaims.AgentsRoutedThrough(ZoneId) };
		Affected.Append(Waiters.TakeZone(ZoneId));
		for (const FMassEntityHandle Agent : Affected) {
			bool bAlreadyIn{ false };
			ReplanAgents.Add(Agent, &bAlreadyIn);
			if (!bAlreadyIn) ToReplan.Add(Agent);
		}
		LaneClaims.DropZone(ZoneId);
		StuckMemory.DropZone(ZoneId, Zone->bRemoved);
		Zone->SeenInside.Reset();
		if (Zone->bRemoved) {
			// Destroying the data unregisters it
			if (IsValid(Zone->Data)) Zone->Data->Destroy();
			if (IsValid(Zone->ShapeActor)) Zone->ShapeActor->Destroy();
			Zones.Remove(ZoneId);
			continue;
		}
		Build(*Zone);
		// Its Max inside turned off: nobody waits for it any more. Kept otherwise, so its queue stands still while its lanes
		// are rebuilt (an alternating gantry turning)
		if (Zone->BuiltSettings.MaxAgentsInside <= 0) {
			FScopeLock Lock(&FlowLock);
			Zone->Gate.Reset();
		}
		const FZoneGraphStorage* Storage{ GetStorage(ZoneId) };
		FString Standing;
		for (int32 Lane{}; Lane < Zone->StandingLanes.Num(); ++Lane) if (Zone->StandingLanes[Lane]) Standing += FString::Printf(TEXT(" %d"), Lane);
		UE_LOG(LogCrowdZones, Log, TEXT("Zone %d built: %d lanes (%s, direction %d), %.0f cm wide, %d line points, belt %.0f cm/s%s"), ZoneId,
			Storage ? Storage->Lanes.Num() : 0, *UEnum::GetValueAsString(Zone->BuiltSettings.Flow), Zone->BuiltDirection, Zone->BuiltWidth,
			Zone->BuiltCentreLine.Num(), Zone->BuiltSettings.BeltCmPerSecond, Standing.IsEmpty() ? TEXT("") : *(TEXT(", standing lanes") + Standing));
	}
	ChangedZones.Reset();
	NumBeltZones = NumCountedZones = NumGatedZones = 0;
	for (const TPair<int32, FCrowdZone>& Zone : Zones) {
		if (Zone.Value.bRemoved) continue;
		const bool bGated{ Zone.Value.BuiltSettings.MaxAgentsInside > 0 };
		if (Zone.Value.BuiltSettings.BeltCmPerSecond > 0.f) ++NumBeltZones;
		if (bGated) ++NumGatedZones;
		if (bGated || CrowdZoneFlow::CountsAgentsInside(Zone.Value.BuiltSettings.Flow)) ++NumCountedZones;
	}

	// Their StateTrees only tick when signalled
	if (!ToReplan.IsEmpty()) {
		if (UMassSignalSubsystem* Signals{ GetWorld()->GetSubsystem<UMassSignalSubsystem>() }) Signals->SignalEntities(UE::Mass::Signals::StateTreeActivate, ToReplan);
	}

	// Walking agents' routes were made with the old lanes: they plan again (spread out, like after a navmesh rebuild)
	if (!bRoutesChanged) return;
	bRoutesChanged = false;
	// ... and what the path searches know of the zones (an alternating zone turning isn't a change: it leaves the zones where they
	// are, and its way is looked at again with the rest)
	{
		FScopeLock Lock(&CostSnapshotLock);
		bCostSnapshotStale = true;
		// The zones' shapes changed: which polygons are in them is found again
		PolygonZones.Reset();
	}
	if (UWaypointHandlerSubsystem* Waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() }) Waypoints->NotifyRoutesChanged();
}

void UCrowdZoneSubsystem::ReportStuck(FMassEntityHandle Agent, const FVector& Location) {
	// The zones it was going through and is at (in, or in front of an end), and one it stands in: not every zone nearby
	// (the down escalator next to the up one it was queuing for)
	TOptional<TArray<FCrowdLaneKey>> OnLanes;
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	TArray<int32> StuckZones;
	TArray<FCrowdLaneKey> StuckLanes;
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved) continue;
		const bool bRouted{ FindOwnLane(OnLanes, Agent, Pair.Key) != nullptr };
		const bool bAtIt{ bRouted
			? CrowdLaneRouting::IsAtZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Location, Tuning.Stuck.StuckNearZone, Tuning.Layout.FloorTolerance)
			: CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Location, Tuning.Layout.FloorTolerance) };
		if (!bAtIt) continue;
		StuckZones.Add(Pair.Key);
		for (const FCrowdLaneKey& Lane : *OnLanes) if (Lane.ZoneId == Pair.Key) StuckLanes.Add(Lane);
	}
	if (StuckZones.IsEmpty()) return;
	UE_LOG(LogCrowdZones, Verbose, TEXT("Agent %s stuck at %d zone(s): avoids them for %.0f s"), *Agent.DebugGetDescription(), StuckZones.Num(),
		Tuning.Stuck.StuckMemorySeconds);
	const double Now{ GetWorld()->GetTimeSeconds() };
	StuckMemory.Remember(Agent, MoveTemp(StuckZones), MoveTemp(StuckLanes), Now, Now + Tuning.Stuck.StuckMemorySeconds);
}

TArray<int32> UCrowdZoneSubsystem::GetAvoidedZones(FMassEntityHandle Agent) const {
	const FCrowdStuckMemory::FEntry* Entry{ StuckMemory.Find(Agent, GetWorld()->GetTimeSeconds()) };
	return Entry ? Entry->Zones : TArray<int32>();
}

void UCrowdZoneSubsystem::ClaimLanes(FMassEntityHandle Agent, TConstArrayView<FCrowdLaneClaim> Claims) {
	LaneClaims.Claim(Agent, Claims, GetWorld()->GetTimeSeconds());
	// A new route (whatever made it): what it compared its old one with is no longer what it compares with
	Reconsidering.Remove(Agent);
	// The queues changed: the next path search looks at the zones afresh, so agents planning together see each other's claims
	// (not all go to the gantry that looked empty)
	if (!Claims.IsEmpty()) {
		FScopeLock Lock(&CostSnapshotLock);
		bCostSnapshotStale = true;
	}
	// A new route that no longer goes into a zone it waited at: out of that queue (held there, it would never get away)
	TArray<int32, TInlineAllocator<4>> Through;
	for (const FCrowdLaneClaim& Claim : Claims) Through.AddUnique(Claim.Lane.ZoneId);
	LeaveGates(Agent, Through);
}

void UCrowdZoneSubsystem::ReleaseLanes(FMassEntityHandle Agent) {
	if (!LaneClaims.LanesOf(Agent).IsEmpty()) {
		FScopeLock Lock(&CostSnapshotLock);
		bCostSnapshotStale = true;
	}
	LaneClaims.Release(Agent);
	ReplanAgents.Remove(Agent);
	Reconsidering.Remove(Agent);
	LeaveGates(Agent, {});
}

void UCrowdZoneSubsystem::LeaveGates(FMassEntityHandle Agent, TConstArrayView<int32> Keep) {
	if (NumGatedZones == 0) return;
	FScopeLock Lock(&FlowLock);
	for (TPair<int32, FCrowdZone>& Pair : Zones) {
		if (Pair.Value.BuiltSettings.MaxAgentsInside > 0 && !Keep.Contains(Pair.Key)) Pair.Value.Gate.Leave(Agent);
	}
}

int32 UCrowdZoneSubsystem::GetLaneLoad(int32 ZoneId, int32 LaneIndex, FMassEntityHandle Except) const {
	return LaneClaims.Load({ ZoneId, LaneIndex }, GetWorld()->GetTimeSeconds(), Except);
}

void UCrowdZoneSubsystem::LaneCounts(float Width, int32& OutForward, int32& OutBackward, ECrowdLaneFlow Flow, int32 LaneCount) {
	// As many as fit the settings' LaneWidth apart, or as many as asked for, but no more than fit MinLaneWidth apart (lanes
	// past the walls or off the navmesh are never taken)
	const FCrowdLaneLayoutTuning& Tuning{ UCrowdLaneSettings::Get().Layout };
	const float Usable{ Width - 2.f * Tuning.WallClearance };
	const int32 Lanes{ LaneCount > 0 ? FMath::Min(LaneCount, FMath::Max(1, FMath::FloorToInt32(Usable / Tuning.MinLaneWidth)))
		: FMath::FloorToInt32(Usable / Tuning.LaneWidth) };
	if (!CrowdZoneFlow::HasLanesBothWays(Flow)) {
		OutForward = FMath::Max(Lanes, 1);
		OutBackward = 0;
		return;
	}
	const int32 BothWays{ FMath::Max(Lanes, 2) };
	OutForward = (BothWays + 1) / 2;
	OutBackward = BothWays - OutForward;
}

float UCrowdZoneSubsystem::LaneWidthFor(float Width, int32 Lanes, int32 LaneCount) {
	// Asked for: the width between the wall clearances shared out (fewer lanes are wider, more narrower)
	const FCrowdLaneLayoutTuning& Tuning{ UCrowdLaneSettings::Get().Layout };
	if (LaneCount <= 0 || Lanes <= 0) return Tuning.LaneWidth;
	return FMath::Max(Tuning.MinLaneWidth, (Width - 2.f * Tuning.WallClearance) / Lanes);
}

float UCrowdZoneSubsystem::MinWidthFor(int32 Lanes) {
	const FCrowdLaneLayoutTuning& Tuning{ UCrowdLaneSettings::Get().Layout };
	return float(FMath::Max(Lanes, 1)) * Tuning.MinLaneWidth + 2.f * Tuning.WallClearance + 1.f;
}

TArray<FVector> UCrowdZoneSubsystem::CleanLine(TConstArrayView<FVector> CentreLine) {
	TArray<FVector> Line;
	for (const FVector& Point : CentreLine) {
		if (Line.IsEmpty() || FVector::Dist2D(Line.Last(), Point) >= CrowdZones::MinPointSpacing) Line.Add(Point);
	}
	return Line;
}

FZoneLaneProfileRef UCrowdZoneSubsystem::GetLaneProfile(int32 Forward, int32 Backward, float Width) {
	// Added for this world only: Deinitialize takes them out again, so they never reach a saved config
	TArray<FZoneLaneProfile>* Profiles{ CrowdZones::GetSettingsProfiles() };
	if (!ensureMsgf(Profiles, TEXT("UZoneGraphSettings::LaneProfiles not found: corridor lanes can't be made"))) return {};

	const FGuid Id{ CrowdZones::ProfileIdTag, uint32(Forward), uint32(Backward), uint32(FMath::RoundToInt32(Width)) };
	if (const FZoneLaneProfile* Existing{ Profiles->FindByPredicate([&Id](const FZoneLaneProfile& Profile) { return Profile.ID == Id; }) }) {
		return FZoneLaneProfileRef(*Existing);
	}

	// Profile lanes go from the right of the line's direction to its left: the backward lanes on its right, the forward
	// ones on its left, so walkers both ways keep left (as in Singapore)
	FZoneLaneProfile Profile;
	Profile.ID = Id;
	Profile.Name = *FString::Printf(TEXT("CrowdLanes_%d_%d_%d"), Forward, Backward, FMath::RoundToInt32(Width));
	for (int32 i{}; i < Backward + Forward; ++i) {
		FZoneLaneDesc& Lane{ Profile.Lanes.AddDefaulted_GetRef() };
		Lane.Width = float(FMath::RoundToInt32(Width));
		Lane.Direction = i < Backward ? EZoneLaneDirection::Backward : EZoneLaneDirection::Forward;
	}
	Profiles->Add(Profile);
	AddedProfiles.Add(Id);
	return FZoneLaneProfileRef(Profile);
}

int32 UCrowdZoneSubsystem::AddCorridor(TConstArrayView<FVector> CentreLine, float Width, const FCrowdZoneSettings& Settings) {
	UWorld* World{ GetWorld() };
	TArray<FVector> Line{ CleanLine(CentreLine) };
	if (!World || Line.Num() < 2) return INDEX_NONE;

	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	// Registers itself with UZoneGraphSubsystem when made (empty until built)
	AZoneGraphData* Data{ World->SpawnActor<AZoneGraphData>(Spawn) };
	AActor* ShapeActor{ World->SpawnActor<AActor>(Spawn) };
	if (!Data || !ShapeActor) {
		if (Data) Data->Destroy();
		if (ShapeActor) ShapeActor->Destroy();
		return INDEX_NONE;
	}

	const int32 ZoneId{ NextZoneId++ };
	FCrowdZone& Zone{ NewZones.Add(ZoneId) };
	Zone.Data = Data;
	Zone.ShapeActor = ShapeActor;
	Zone.Shape = NewObject<UZoneShapeComponent>(ShapeActor, TEXT("CorridorLanes"));
	ShapeActor->SetRootComponent(Zone.Shape);
	Zone.Shape->RegisterComponent();
	Zone.CentreLine = MoveTemp(Line);
	Zone.Width = Width;
	Zone.Settings = Settings;
	ChangedZones.Add(ZoneId);
	bRoutesChanged = true;
	return ZoneId;
}

FCrowdZone* UCrowdZoneSubsystem::FindZone(int32 ZoneId) {
	FCrowdZone* Zone{ Zones.Find(ZoneId) };
	return Zone ? Zone : NewZones.Find(ZoneId);
}

bool UCrowdZoneSubsystem::UpdateCorridor(int32 ZoneId, TConstArrayView<FVector> CentreLine, float Width, const FCrowdZoneSettings& Settings) {
	// Changes only what routes don't read (what the next build uses), so it can be done while they're planned
	FCrowdZone* Zone{ FindZone(ZoneId) };
	TArray<FVector> Line{ CleanLine(CentreLine) };
	if (!Zone || Zone->bRemoved || Line.Num() < 2) return false;
	Zone->CentreLine = MoveTemp(Line);
	Zone->Width = Width;
	Zone->Settings = Settings;
	ChangedZones.Add(ZoneId);
	bRoutesChanged = true;
	return true;
}

ECrowdZoneAccess UCrowdZoneSubsystem::CheckAccess(int32 ZoneId, int32 Direction, FMassEntityHandle Agent, bool bRouteEndsInZone, double Now, bool bRecord) {
	FCrowdZone* Zone{ Zones.Find(ZoneId) };
	if (!Zone || Zone->bRemoved) return ECrowdZoneAccess::Allowed;
	// Going through it on its last route counts as in it; others in it are those heading into it or standing in it
	const bool bInIt{ bRouteEndsInZone || LaneClaims.IsInZone(Agent, ZoneId, Now) };
	const int32 Claimed{ LaneClaims.ZoneLoad(ZoneId, Now, Agent) };
	FScopeLock Lock(&FlowLock);
	FCrowdAlternatingState Asked{ Zone->Alternating };
	const ECrowdZoneAccess Access{ CrowdZoneFlow::DecideAccess(Zone->BuiltSettings, Zone->BuiltDirection, bRecord ? Zone->Alternating : Asked,
		Direction, bInIt, FMath::Max(Claimed, Zone->AgentsInside), Now, UCrowdLaneSettings::Get().Flow) };
	UE_CLOG(Access == ECrowdZoneAccess::Wait, LogCrowdZones, Verbose, TEXT("Zone %d waits: way %d, %d claimed, %d standing in it, waited since %.1f (now %.1f)%s"),
		ZoneId, Zone->Alternating.Direction, Claimed, Zone->AgentsInside, Zone->Alternating.OppositeWaitingSince, Now,
		Zone->Alternating.bSwitchRequested ? TEXT(", switching") : TEXT(""));
	return Access;
}

void UCrowdZoneSubsystem::CountAgents(TConstArrayView<FCrowdZoneAgentSample> Agents) {
	FScopeLock Lock(&FlowLock);
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	const double FloorTolerance{ Tuning.Layout.FloorTolerance };
	const double Now{ GetWorld()->GetTimeSeconds() };
	for (TPair<int32, FCrowdZone>& Pair : Zones) {
		FCrowdZone& Zone{ Pair.Value };
		Zone.AgentsInside = 0;
		// A Max inside counts everyone in it, standing or walking, whichever way (its box first: most agents are nowhere near)
		if (!Zone.bRemoved && Zone.BuiltSettings.MaxAgentsInside > 0) {
			CountScratchInside.Reset();
			for (const FCrowdZoneAgentSample& Agent : Agents) {
				if (CrowdZonesPerf::PassesBoundsReject(Zone, Agent.Location, 0., FloorTolerance)
					&& CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Agent.Location, FloorTolerance)) {
					// How deep in it is from either end, so the gate makes room once one let in is past its pass depth
					CountScratchInside.Add({ Agent.Entity, CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Agent.Location, 1),
						CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Agent.Location, -1) });
				}
			}
			Zone.Gate.Update(CountScratchInside, Zone.BuiltSettings.MaxAgentsInside, Zone.BuiltSettings.PassDepth, Now, Tuning.Gates);
		}
		if (Zone.bRemoved || !CrowdZoneFlow::CountsAgentsInside(Zone.BuiltSettings.Flow)) {
			Zone.SeenInside.Reset();
			continue;
		}
		TSet<FMassEntityHandle>& WellInside{ CountScratchSeen };
		WellInside.Reset();
		const double Entrance{ CrowdZones::EntranceDepthOf(Zone.BuiltCentreLine) };
		// The way it goes now (flat), and its depth from the end it leads out by
		const FVector Way{ Zone.BuiltCentreLine.Num() >= 2 ? (Zone.BuiltCentreLine.Last() - Zone.BuiltCentreLine[0]).GetSafeNormal2D() * double(Zone.BuiltDirection)
			: FVector::ZeroVector };
		for (const FCrowdZoneAgentSample& Agent : Agents) {
			if (!CrowdZonesPerf::PassesBoundsReject(Zone, Agent.Location, 0., FloorTolerance)
				|| !CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Agent.Location, FloorTolerance)) {
				continue;
			}
			// Past its entrances, or walking out by the end it leads to: agents waiting at its ends are nudged in and out by
			// the crowd and don't count, but one still walking out does, or the zone turned with it 50 cm from the end and it
			// came out against the new way, into those coming in (2026-11-17)
			const bool bAtEntrance{ CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Agent.Location, 1) <= Entrance
				|| CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Agent.Location, -1) <= Entrance };
			const bool bWalkingOut{ Agent.bMoving && FVector::DotProduct(Agent.Velocity, Way) > 0.
				&& CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Agent.Location, -Zone.BuiltDirection) <= Entrance };
			if (bAtEntrance && !bWalkingOut) continue;
			WellInside.Add(Agent.Entity);
			// Going through it, not standing in it (lingering, at a waypoint)
			if (Agent.bMoving) ++Zone.AgentsInside;
		}
		// Seen well inside and now gone: through it, so its claims here end (they're made long enough for a slow crowd,
		// CrowdZones::ClaimSpeed). Not on leaving its entrance area: waiting agents jostled across its mouth keep theirs
		for (const FMassEntityHandle Agent : Zone.SeenInside) {
			if (!WellInside.Contains(Agent)) LaneClaims.ReleaseZone(Agent, Pair.Key);
		}
		// Swapped, not moved: the scratch set takes the old set's allocation; it's Reset before the next zone uses it
		Swap(Zone.SeenInside, WellInside);
	}
}

const FCrowdLaneKey* UCrowdZoneSubsystem::FindOwnLane(TOptional<TArray<FCrowdLaneKey>>& Lanes, FMassEntityHandle Agent, int32 ZoneId) const {
	if (!Lanes) Lanes = LaneClaims.LanesOf(Agent);
	return Lanes->FindByPredicate([ZoneId](const FCrowdLaneKey& Lane) { return Lane.ZoneId == ZoneId; });
}

int32 UCrowdZoneSubsystem::FindGateAhead(FMassEntityHandle Agent, const FVector& Location, double MaxBefore, double MaxBeside, double MaxDepth,
	int32& OutDirection, FCrowdMouthOffset& OutOffset) const {
	const double FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
	const auto IsGated = [](const FCrowdZone& Zone) {
		return !Zone.bRemoved && Zone.BuiltSettings.MaxAgentsInside > 0 && Zone.BuiltCentreLine.Num() >= 2;
	};
	// Let into one and in it: it takes its place there, and held at the next one's mouth, two such zones end to end could
	// wait on each other. Only if it was let in: one the crowd pushed into the gantry beside its own isn't let off its queue
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		if (IsGated(Pair.Value) && CrowdZonesPerf::PassesBoundsReject(Pair.Value, Location, 0., FloorTolerance) && Pair.Value.Gate.IsAdmitted(Agent)
			&& CrowdLaneRouting::IsInZone(Pair.Value.BuiltCentreLine, Pair.Value.BuiltWidth, Location, FloorTolerance)) {
			return INDEX_NONE;
		}
	}
	TOptional<TArray<FCrowdLaneKey>> AgentLanes;	// Looked up once it's near a gated zone
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (!IsGated(Zone)) continue;
		const TArray<FVector>& Line{ Zone.BuiltCentreLine };
		// Before the mouth: from as far as its queue reaches
		const double Before{ MaxBefore + Zone.Gate.GetQueueDepth() };
		const double Near{ Zone.BuiltWidth * 0.5 + Before + MaxBeside + MaxDepth };
		if (!CrowdZonesPerf::PassesBoundsReject(Zone, Location, Near, FloorTolerance)
			|| (FVector::Dist2D(Location, Line[0]) > Near && FVector::Dist2D(Location, Line.Last()) > Near)) continue;
		// The way it goes in: its route's lane here, or the way it queued (its claims are dropped while the lanes are
		// rebuilt). An agent with neither isn't going in
		const FZoneGraphStorage* Storage{ GetStorage(Pair.Key) };
		const FCrowdLaneKey* Own{ Storage ? FindOwnLane(AgentLanes, Agent, Pair.Key) : nullptr };
		int32 Direction{ Own ? CrowdLaneRouting::LaneWayAlong(*Storage, Own->LaneIndex, Line) : 0 };
		if (Direction == 0) Direction = Zone.Gate.GetQueuedDirection(Agent).Get(0);
		// In front of that mouth (or just inside it), not beside the zone part way along nor past its other end
		FCrowdMouthOffset Offset;
		if (Direction == 0 || !CrowdLaneRouting::OffsetFromMouth(Line, Direction, Location, FloorTolerance, Offset)) continue;
		if (Offset.Along < -Before || Offset.Along > MaxDepth || Offset.Beside > Zone.BuiltWidth * 0.5 + MaxBeside) continue;
		OutDirection = Direction;
		OutOffset = Offset;
		return Pair.Key;
	}
	return INDEX_NONE;
}

bool UCrowdZoneSubsystem::AskToWalkOn(FMassEntityHandle Agent, const FVector& Location, float PersonalSpace, float Speed, FVector& OutPlace,
	FVector& OutInward, float Patience, float Pace) {
	if (NumGatedZones == 0) return true;
	FScopeLock Lock(&FlowLock);
	const FCrowdGateTuning& Tuning{ UCrowdLaneSettings::Get().Gates };
	int32 Direction{};
	FCrowdMouthOffset Offset;
	// Asks from AskDistance behind the back of the queue (or before the mouth), as far to either side of the zone's line, and
	// from up to HoldDistance inside (pushed in)
	const int32 ZoneId{ FindGateAhead(Agent, Location, Tuning.AskDistance, Tuning.AskDistance, Tuning.HoldDistance, Direction, Offset) };
	FCrowdZone* Zone{ ZoneId != INDEX_NONE ? Zones.Find(ZoneId) : nullptr };
	FCrowdQueueSpot Spot;
	if (!Zone || Zone->Gate.AskToEnter(Agent, Zone->BuiltSettings.MaxAgentsInside, GetWorld()->GetTimeSeconds(),
		FCrowdGateAsk{ Offset.Along, Direction, PersonalSpace, Speed, Patience, Pace, GetTypeHash(Agent) }, Tuning, Spot)) {
		return true;
	}
	OutPlace = PlaceInWorld(*Zone, Offset, Spot, Location.Z);
	OutInward = Offset.Inward;
	return false;
}

FVector UCrowdZoneSubsystem::PlaceInWorld(const FCrowdZone& Zone, const FCrowdMouthOffset& Mouth, const FCrowdQueueSpot& Spot, double Z) {
	// Before the mouth it goes in by, to the side of the zone's line by its own lean; in a zone with lanes both ways, in the
	// middle of its keep-left half, out of the way of those coming out
	const FVector Left{ Mouth.Inward.Y, -Mouth.Inward.X, 0. };
	const double Aside{ CrowdZoneFlow::HasLanesBothWays(Zone.BuiltSettings.Flow) ? Zone.BuiltWidth * 0.25 : 0. };
	FVector Place{ Mouth.Mouth + Mouth.Inward * Spot.Along + Left * (Aside + Spot.Beside) };
	Place.Z = Z;
	return Place;
}

bool UCrowdZoneSubsystem::IsQueued(FMassEntityHandle Agent) const {
	if (NumGatedZones == 0) return false;
	FScopeLock Lock(&FlowLock);
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		if (!Pair.Value.bRemoved && Pair.Value.BuiltSettings.MaxAgentsInside > 0 && Pair.Value.Gate.IsQueued(Agent)) return true;
	}
	return false;
}

bool UCrowdZoneSubsystem::GetQueuePlace(FMassEntityHandle Agent, double Z, FVector& OutPlace, FVector& OutInward) const {
	if (NumGatedZones == 0) return false;
	FScopeLock Lock(&FlowLock);
	const double FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || Zone.BuiltSettings.MaxAgentsInside <= 0 || Zone.BuiltCentreLine.Num() < 2) continue;
		FCrowdQueueSpot Spot;
		if (!Zone.Gate.GetPlace(Agent, Spot)) continue;
		// The mouth it goes in by, from the end of the zone's line it queued at
		const int32 Direction{ Zone.Gate.GetQueuedDirection(Agent).Get(1) };
		const FVector& End{ Direction >= 0 ? Zone.BuiltCentreLine[0] : Zone.BuiltCentreLine.Last() };
		FCrowdMouthOffset Mouth;
		if (!CrowdLaneRouting::OffsetFromMouth(Zone.BuiltCentreLine, Direction, End, FloorTolerance, Mouth)) continue;
		OutPlace = PlaceInWorld(Zone, Mouth, Spot, Z);
		OutInward = Mouth.Inward;
		return true;
	}
	return false;
}

void UCrowdZoneSubsystem::TakeAgentsToWake(TArray<FMassEntityHandle>& Out) {
	if (NumGatedZones == 0) return;
	FScopeLock Lock(&FlowLock);
	for (TPair<int32, FCrowdZone>& Pair : Zones) Pair.Value.Gate.TakeAgentsToWake(Out);
}

bool UCrowdZoneSubsystem::IsQueuedAtGate(FMassEntityHandle Agent, const FVector& Location, float Patience) const {
	if (NumGatedZones == 0) return false;
	FScopeLock Lock(&FlowLock);
	const FCrowdGateTuning& Tuning{ UCrowdLaneSettings::Get().Gates };
	int32 Direction{};
	FCrowdMouthOffset Offset;
	const int32 ZoneId{ FindGateAhead(Agent, Location, Tuning.QueueReach, Tuning.QueueReach, Tuning.HoldDistance, Direction, Offset) };
	const FCrowdZone* Zone{ ZoneId != INDEX_NONE ? Zones.Find(ZoneId) : nullptr };
	if (!Zone || Zone->Gate.IsAdmitted(Agent) || Zone->Gate.IsJammed(GetWorld()->GetTimeSeconds(), Tuning.GiveUpAfter(Patience))) return false;
	return Zone->Gate.IsQueued(Agent) || Zone->Gate.IsFull(Zone->BuiltSettings.MaxAgentsInside);
}

int32 UCrowdZoneSubsystem::GateAhead(const FCrowdZone& Zone, int32 ZoneId, FMassEntityHandle Agent, double Now) const {
	// Before it there: its queue, and those on their way to it (their routes' claims on it, beyond the agents in it), so the
	// queue's agents don't all go to the one gantry that looked empty
	const int32 Heading{ FMath::Max(LaneClaims.ZoneLoad(ZoneId, Now, Agent) - Zone.Gate.GetLoad(), 0) };
	return FMath::Max(Zone.Gate.CountAhead(Agent), Heading);
}

double UCrowdZoneSubsystem::GateWaitSeconds(const FCrowdZone& Zone, int32 Ahead, double Pace) const {
	// A turn not measured yet taking as long as the asker's own walk through the zone
	return Zone.Gate.EstimateWait(Ahead, Zone.BuiltSettings.MaxAgentsInside, CrowdLaneRouting::Length(Zone.BuiltCentreLine) / Pace);
}

bool UCrowdZoneSubsystem::IsAtGate(FMassEntityHandle Agent) const {
	if (NumGatedZones == 0) return false;
	FScopeLock Lock(&FlowLock);
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.BuiltSettings.MaxAgentsInside > 0 && (Zone.Gate.IsQueued(Agent) || Zone.Gate.IsAdmitted(Agent))) return true;
	}
	return false;
}

bool UCrowdZoneSubsystem::GetZoneStatus(int32 ZoneId, FCrowdZoneStatus& OutStatus) const {
	FScopeLock Lock(&FlowLock);
	const FCrowdZone* Zone{ Zones.Find(ZoneId) };
	if (!Zone || Zone->bRemoved) return false;
	OutStatus.AgentsInside = Zone->AgentsInside;
	OutStatus.GateLoad = Zone->Gate.GetLoad();
	OutStatus.QueuedCount = Zone->Gate.NumQueued();
	OutStatus.FlowDirection = GetFlowDirection(ZoneId);
	OutStatus.bSwitchRequested = Zone->Alternating.bSwitchRequested;
	return true;
}

ECrowdZoneKind UCrowdZoneSubsystem::KindsOf(const FCrowdZone& Zone) const {
	const double Rise{ Zone.BuiltCentreLine.Num() >= 2 ? Zone.BuiltCentreLine.Last().Z - Zone.BuiltCentreLine[0].Z : 0. };
	return CrowdZoneFlow::KindsOf(Zone.BuiltSettings, Rise, double(UCrowdLaneSettings::Get().RouteChoice.EscalatorMinRiseCm));
}

bool UCrowdZoneSubsystem::ChooseOtherGate(FMassEntityHandle Agent, const FVector& Location, float Patience, float Speed, ECrowdZoneKind BlockedZones) {
	if (NumGatedZones < 2) return false;
	FScopeLock Lock(&FlowLock);
	const UCrowdLaneSettings& Settings{ UCrowdLaneSettings::Get() };
	const FCrowdGateTuning& Tuning{ Settings.Gates };
	const double Now{ GetWorld()->GetTimeSeconds() };
	int32 Direction{};
	FCrowdMouthOffset Offset;
	const int32 HereId{ FindGateAhead(Agent, Location, Tuning.QueueReach, Tuning.QueueReach, Tuning.HoldDistance, Direction, Offset) };
	const FCrowdZone* Here{ HereId != INDEX_NONE ? Zones.Find(HereId) : nullptr };
	if (!Here || Here->Gate.IsAdmitted(Agent)) return false;
	const int32 MaxHere{ Here->BuiltSettings.MaxAgentsInside };
	if (!Here->Gate.IsQueued(Agent) && !Here->Gate.IsFull(MaxHere)) return false;
	// It already chose to leave this one (or got stuck at it), and its route came back through it all the same (the way round
	// too long): it waits here, keeping its place
	const TArray<int32> Avoided{ GetAvoidedZones(Agent) };
	if (Avoided.Contains(HereId)) return false;

	// At least the slowest pace a lane claim assumes (an agent whose speed isn't set yet)
	const double Pace{ FMath::Max(double(Speed), double(Settings.LaneChoice.MinClaimSpeed)) };
	// How long it takes to get through a zone from Mouth: the walk there, and the wait for the Ahead before it (a turn not
	// measured yet taking as long as its own walk through the zone)
	const auto TimeThrough = [&](const FCrowdZone& Zone, const FVector& Mouth, int32 Ahead) {
		return GateWaitSeconds(Zone, Ahead, Pace) + FVector::Dist2D(Location, Mouth) / Pace;
	};
	const double StayCost{ TimeThrough(*Here, Offset.Mouth, Here->Gate.CountAhead(Agent)) };

	// The other gantries of the bank (beside this one's mouth, no further than the zone's width ahead or behind), open its way
	// (zones it already avoids aren't asked)
	const double MinAlignment{ FMath::Cos(FMath::DegreesToRadians(double(Tuning.SwitchMaxAngle))) };
	TArray<TPair<int32, double>, TInlineAllocator<8>> Others;
	int32 BestId{ INDEX_NONE };
	double BestCost{ StayCost };
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Pair.Key == HereId || Zone.bRemoved || Zone.BuiltSettings.MaxAgentsInside <= 0 || Avoided.Contains(Pair.Key)) continue;
		// An agent doesn't move to a gantry it never goes through (its personality's BlockedZones)
		if (BlockedZones != ECrowdZoneKind::None && EnumHasAnyFlags(KindsOf(Zone), BlockedZones)) continue;
		int32 Way{};
		FVector Mouth;
		if (!CrowdLaneRouting::FindBankMouth(Zone.BuiltCentreLine, Offset.Inward, Offset.Mouth, Location, MinAlignment, Tuning.SwitchReach,
			Here->BuiltWidth, Settings.Layout.FloorTolerance, Way, Mouth)) {
			continue;
		}
		if (CheckAccess(Pair.Key, Way, Agent, false, Now, /*bRecord*/ false) != ECrowdZoneAccess::Allowed) continue;
		// Before it there: its queue, and those on their way to it (their routes' claims on it, beyond the agents in it), so
		// the queue's agents don't all go to the one gantry that looked empty
		const double Cost{ TimeThrough(Zone, Mouth, GateAhead(Zone, Pair.Key, Agent, Now)) };
		Others.Emplace(Pair.Key, Cost);
		if (Cost < BestCost) {
			BestCost = Cost;
			BestId = Pair.Key;
		}
	}
	if (BestId == INDEX_NONE || StayCost - BestCost < Tuning.SwitchSaving(Patience)) return false;

	// Its next routes go round this one and the others no quicker than that one, so they take it through that one. It
	// leaves this queue only once its new route doesn't come through here (ClaimLanes)
	TArray<int32, TInlineAllocator<8>> Avoid{ HereId };
	for (const TPair<int32, double>& Other : Others) {
		if (Other.Key != BestId && Other.Value >= BestCost) Avoid.Add(Other.Key);
	}
	UE_LOG(LogCrowdZones, Verbose, TEXT("Agent %s chooses zone %d (%.0f s) over zone %d's queue (%.0f s)"), *Agent.DebugGetDescription(), BestId,
		BestCost, HereId, StayCost);
	StuckMemory.Avoid(Agent, Avoid, Now, Now + Settings.Stuck.StuckMemorySeconds);
	return true;
}

void UCrowdZoneSubsystem::SwitchAlternatingZones() {
	FScopeLock Lock(&FlowLock);
	for (TPair<int32, FCrowdZone>& Zone : Zones) {
		FCrowdAlternatingState& State{ Zone.Value.Alternating };
		// Asked and not turned yet (it stays asked until its lanes are rebuilt, so nobody new gets in meanwhile)
		if (!CrowdZoneFlow::CanTurn(Zone.Value.BuiltSettings.Flow) || !State.bSwitchRequested || State.Direction != Zone.Value.BuiltDirection) continue;
		State.Direction = -State.Direction;
		ChangedZones.Add(Zone.Key);
		UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d switches way (now %d)"), Zone.Key, State.Direction);
	}
}

bool UCrowdZoneSubsystem::IsWaitingForBelt(FMassEntityHandle Agent, const FVector& Location) const {
	if (NumBeltZones == 0) return false;
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	TOptional<TArray<FCrowdLaneKey>> AgentLanes;
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || Zone.BuiltSettings.BeltCmPerSecond <= 0.f) continue;
		const FZoneGraphStorage* Storage{ GetStorage(Pair.Key) };
		const FCrowdLaneKey* Own{ Storage ? FindOwnLane(AgentLanes, Agent, Pair.Key) : nullptr };
		if (!Own) continue;
		// Before or just inside the mouth its lane goes in by, and not far to its side
		FCrowdMouthOffset Offset;
		const int32 Way{ CrowdLaneRouting::LaneWayAlong(*Storage, Own->LaneIndex, Zone.BuiltCentreLine) };
		if (Way != 0 && CrowdLaneRouting::OffsetFromMouth(Zone.BuiltCentreLine, Way, Location, Tuning.Layout.FloorTolerance, Offset)
			&& Offset.Along >= -Tuning.Belts.BeltQueueReach && Offset.Along <= Tuning.Belts.BeltQueueDepth
			&& FMath::Abs(Offset.Beside) <= Zone.BuiltWidth * 0.5 + Tuning.Belts.BeltQueueAside) return true;
	}
	return false;
}

bool UCrowdZoneSubsystem::GetBeltVelocity(const FVector& Location, FVector& OutVelocity, FMassEntityHandle Agent, FBeltLane* OutLane) const {
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	const double FloorTolerance{ Tuning.Layout.FloorTolerance };
	TOptional<TArray<FCrowdLaneKey>> AgentLanes;	// Looked up once it's on a belt
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || Zone.BuiltSettings.BeltCmPerSecond <= 0.f) continue;
		if (!CrowdZonesPerf::PassesBoundsReject(Zone, Location, 0., FloorTolerance)
			|| !CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Location, FloorTolerance)) continue;
		const FZoneGraphStorage* Storage{ GetStorage(Pair.Key) };
		FVector LaneDirection;
		// Its route's lane here: the way it's going through the zone (claims are dropped when the zone is rebuilt, so the
		// index is this build's)
		if (Storage && Agent.IsSet()) {
			const FCrowdLaneKey* Own{ FindOwnLane(AgentLanes, Agent, Pair.Key) };
			FVector OnLane;
			if (Own && CrowdLaneRouting::LaneDirectionAt(*Storage, Own->LaneIndex, Location, LaneDirection, &OnLane)) {
				OutVelocity = LaneDirection * Zone.BuiltSettings.BeltCmPerSecond;
				if (OutLane) {
					const int32 Way{ CrowdLaneRouting::LaneWayAlong(*Storage, Own->LaneIndex, Zone.BuiltCentreLine) };
					*OutLane = { true, Zone.IsStandingLane(Own->LaneIndex), CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Location, -Way),
						(Location - OnLane) * FVector(1., 1., 0.) };
				}
				return true;
			}
		}
		// Otherwise by where it is, not where it heads: a belt that followed the agent's heading would turn round whenever
		// the agent turned (pushed back by the crowd or its steering), and carry it back and forth
		double Margin, LaneWidth;
		int32 Nearest{ INDEX_NONE };
		if (!Storage || !CrowdLaneRouting::NearestLaneDirection(*Storage, Location, LaneDirection, &Margin, &LaneWidth, &Nearest)) continue;
		// Right between a two-way belt's two ways (within a share of the lane's own width): on neither, or an agent there
		// would be carried one way then the other as it sways across the line
		if (Margin < Tuning.Belts.BeltDeadBandShare * LaneWidth) continue;
		OutVelocity = LaneDirection * Zone.BuiltSettings.BeltCmPerSecond;
		if (OutLane) *OutLane = { false, Zone.IsStandingLane(Nearest) };
		return true;
	}
	return false;
}

void UCrowdZoneSubsystem::RemoveZone(int32 ZoneId) {
	// Routes planned meanwhile may still take its lanes once more; they go in ApplyChanges
	FCrowdZone* Zone{ FindZone(ZoneId) };
	if (!Zone) return;
	Zone->bRemoved = true;
	ChangedZones.Add(ZoneId);
	bRoutesChanged = true;
}

const FZoneGraphStorage* UCrowdZoneSubsystem::GetStorage(int32 ZoneId) const {
	const FCrowdZone* Zone{ Zones.Find(ZoneId) };
	return Zone && !Zone->bRemoved && IsValid(Zone->Data) ? &Zone->Data->GetStorage() : nullptr;
}

void UCrowdZoneSubsystem::Build(FCrowdZone& Zone) {
	UZoneGraphSubsystem* ZoneGraph{ UWorld::GetSubsystem<UZoneGraphSubsystem>(GetWorld()) };
	if (!ZoneGraph || !IsValid(Zone.Shape) || !IsValid(Zone.Data)) return;
	// Which way its lanes go: half each way, along its line (one-way), or the way an alternating zone goes now
	int32 Direction{ 1 };
	if (CrowdZoneFlow::CanTurn(Zone.Settings.Flow)) {
		FScopeLock Lock(&FlowLock);
		// Made alternating just now: it starts along its line
		if (!CrowdZoneFlow::CanTurn(Zone.BuiltSettings.Flow)) Zone.Alternating = FCrowdAlternatingState();
		Direction = Zone.Alternating.Direction;
	}
	int32 Forward, Backward;
	LaneCounts(Zone.Width, Forward, Backward, Zone.Settings.Flow, Zone.Settings.LaneCount);
	const float Width{ LaneWidthFor(Zone.Width, Forward + Backward, Zone.Settings.LaneCount) };
	if (Direction < 0) Swap(Forward, Backward);
	const FZoneLaneProfileRef Profile{ GetLaneProfile(Forward, Backward, Width) };
	if (!Profile.ID.IsValid()) return;

	// The line, as sharp points facing along it, up or down its slope (the shape is at the origin, so its points are in
	// world space)
	TArray<FZoneShapePoint>& Points{ Zone.Shape->GetMutablePoints() };
	Points.Reset();
	for (int32 i{}; i < Zone.CentreLine.Num(); ++i) {
		const FVector Ahead{ Zone.CentreLine[FMath::Min(i + 1, Zone.CentreLine.Num() - 1)] };
		const FVector Behind{ Zone.CentreLine[FMath::Max(i - 1, 0)] };
		FZoneShapePoint& Point{ Points.Emplace_GetRef(Zone.CentreLine[i]) };
		Point.Type = FZoneShapePointType::Sharp;
		Point.SetRotationFromForwardAndUp((Ahead - Behind).GetSafeNormal(), FVector::UpVector);
	}
	Zone.Shape->SetCommonLaneProfile(Profile);
	Zone.Shape->UpdateShape();

	// Out of the subsystem while its lanes change, back in once built, so everything holding its lanes sees them go and
	// the new ones arrive
	if (Zone.Data->IsRegistered()) ZoneGraph->UnregisterZoneGraphData(*Zone.Data);
	CrowdZones::FSingleZoneBuilder Builder;
	Builder.BuildShape(*Zone.Shape, *Zone.Data);
	ZoneGraph->RegisterZoneGraphData(*Zone.Data);
	Zone.BuiltCentreLine = Zone.CentreLine;
	Zone.BuiltWidth = Zone.Width;
	Zone.BuiltBounds = FCrowdZone::BoundsOf(Zone.BuiltCentreLine, Zone.BuiltWidth);
	Zone.StandingLanes = Zone.Settings.BeltCmPerSecond > 0.f ? CrowdLaneRouting::StandingLanes(Zone.Data->GetStorage(), Zone.BuiltCentreLine)
		: TArray<bool>();
	FScopeLock Lock(&FlowLock);
	Zone.BuiltSettings = Zone.Settings;
	// Turned (or rebuilt for another reason): a fresh start its new way
	CrowdZoneFlow::OnBuilt(Zone.Alternating, Direction, Zone.BuiltDirection, GetWorld()->GetTimeSeconds());
	Zone.BuiltDirection = Direction;
}
