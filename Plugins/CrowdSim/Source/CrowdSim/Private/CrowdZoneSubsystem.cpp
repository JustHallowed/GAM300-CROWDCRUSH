#include "CrowdZoneSubsystem.h"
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
#if WITH_EDITOR
	GetMutableDefault<UCrowdLaneSettings>()->OnSettingChanged().Remove(LaneSettingsChangedHandle);
#endif
	// The world is going: its actors with it (their EndPlay unregistered the data). Only the settings need restoring
	Zones.Reset();
	NewZones.Reset();
	ChangedZones.Reset();
	ReplanAgents.Reset();
	StuckMemory.Reset();
	Waiters.Reset();
	LaneClaims.Reset();
	if (TArray<FZoneLaneProfile>* Profiles{ CrowdZones::GetSettingsProfiles() }) {
		Profiles->RemoveAll([this](const FZoneLaneProfile& Profile) { return AddedProfiles.Contains(Profile.ID); });
	}
	AddedProfiles.Reset();
	Super::Deinitialize();
}

TStatId UCrowdZoneSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdZoneSubsystem, STATGROUP_Tickables);
}

void UCrowdZoneSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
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
		const FZoneGraphStorage* Storage{ GetStorage(ZoneId) };
		UE_LOG(LogCrowdZones, Log, TEXT("Zone %d built: %d lanes (%s, direction %d), %.0f cm wide, %d line points, belt %.0f cm/s"), ZoneId,
			Storage ? Storage->Lanes.Num() : 0, *UEnum::GetValueAsString(Zone->BuiltSettings.Flow), Zone->BuiltDirection, Zone->BuiltWidth,
			Zone->BuiltCentreLine.Num(), Zone->BuiltSettings.BeltCmPerSecond);
	}
	ChangedZones.Reset();
	NumBeltZones = NumCountedZones = 0;
	for (const TPair<int32, FCrowdZone>& Zone : Zones) {
		if (Zone.Value.bRemoved) continue;
		if (Zone.Value.BuiltSettings.BeltCmPerSecond > 0.f) ++NumBeltZones;
		if (CrowdZoneFlow::CountsAgentsInside(Zone.Value.BuiltSettings.Flow)) ++NumCountedZones;
	}

	// Their StateTrees only tick when signalled
	if (!ToReplan.IsEmpty()) {
		if (UMassSignalSubsystem* Signals{ GetWorld()->GetSubsystem<UMassSignalSubsystem>() }) Signals->SignalEntities(UE::Mass::Signals::StateTreeActivate, ToReplan);
	}

	// Walking agents' routes were made with the old lanes: they plan again (spread out, like after a navmesh rebuild)
	if (!bRoutesChanged) return;
	bRoutesChanged = false;
	if (UWaypointHandlerSubsystem* Waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() }) Waypoints->NotifyRoutesChanged();
}

void UCrowdZoneSubsystem::ReportStuck(FMassEntityHandle Agent, const FVector& Location) {
	// The zones it was going through and is at (in, or in front of an end), and one it stands in: not every zone nearby
	// (the down escalator next to the up one it was queuing for)
	const TArray<FCrowdLaneKey> OnLanes{ LaneClaims.LanesOf(Agent) };
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	TArray<int32> StuckZones;
	TArray<FCrowdLaneKey> StuckLanes;
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved) continue;
		const bool bRouted{ OnLanes.ContainsByPredicate([&Pair](const FCrowdLaneKey& Lane) { return Lane.ZoneId == Pair.Key; }) };
		const bool bAtIt{ bRouted
			? CrowdLaneRouting::IsAtZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Location, Tuning.Stuck.StuckNearZone, Tuning.Layout.FloorTolerance)
			: CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Location, Tuning.Layout.FloorTolerance) };
		if (!bAtIt) continue;
		StuckZones.Add(Pair.Key);
		for (const FCrowdLaneKey& Lane : OnLanes) if (Lane.ZoneId == Pair.Key) StuckLanes.Add(Lane);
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
	const double FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
	for (TPair<int32, FCrowdZone>& Pair : Zones) {
		FCrowdZone& Zone{ Pair.Value };
		Zone.AgentsInside = 0;
		if (Zone.bRemoved || !CrowdZoneFlow::CountsAgentsInside(Zone.BuiltSettings.Flow)) {
			Zone.SeenInside.Reset();
			continue;
		}
		TSet<FMassEntityHandle> WellInside;
		const double Entrance{ CrowdZones::EntranceDepthOf(Zone.BuiltCentreLine) };
		for (const FCrowdZoneAgentSample& Agent : Agents) {
			if (!CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Agent.Location, FloorTolerance)
				|| CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Agent.Location, 1) <= Entrance
				|| CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Agent.Location, -1) <= Entrance) {
				continue;
			}
			// Past its entrances: agents waiting there are nudged in and out by the crowd, and one walking out that close is
			// nearly out (agents coming in have claims)
			WellInside.Add(Agent.Entity);
			// Going through it, not standing in it (lingering, at a waypoint)
			if (Agent.bMoving) ++Zone.AgentsInside;
		}
		// Seen well inside and now gone: through it, so its claims here end (they're made long enough for a slow crowd,
		// CrowdZones::ClaimSpeed). Not on leaving its entrance area: waiting agents jostled across its mouth keep theirs
		for (const FMassEntityHandle Agent : Zone.SeenInside) {
			if (!WellInside.Contains(Agent)) LaneClaims.ReleaseZone(Agent, Pair.Key);
		}
		Zone.SeenInside = MoveTemp(WellInside);
	}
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

bool UCrowdZoneSubsystem::GetBeltVelocity(const FVector& Location, FVector& OutVelocity, FMassEntityHandle Agent) const {
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	TOptional<TArray<FCrowdLaneKey>> AgentLanes;	// Looked up once it's on a belt
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || Zone.BuiltSettings.BeltCmPerSecond <= 0.f) continue;
		if (!CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Location, Tuning.Layout.FloorTolerance)) continue;
		const FZoneGraphStorage* Storage{ GetStorage(Pair.Key) };
		FVector LaneDirection;
		// Its route's lane here: the way it's going through the zone (claims are dropped when the zone is rebuilt, so the
		// index is this build's)
		if (Storage && Agent.IsSet()) {
			if (!AgentLanes) AgentLanes = LaneClaims.LanesOf(Agent);
			const FCrowdLaneKey* Own{ AgentLanes->FindByPredicate([&Pair](const FCrowdLaneKey& Lane) { return Lane.ZoneId == Pair.Key; }) };
			if (Own && CrowdLaneRouting::LaneDirectionAt(*Storage, Own->LaneIndex, Location, LaneDirection)) {
				OutVelocity = LaneDirection * Zone.BuiltSettings.BeltCmPerSecond;
				return true;
			}
		}
		// Otherwise by where it is, not where it heads: a belt that followed the agent's heading would turn round whenever
		// the agent turned (pushed back by the crowd or its steering), and carry it back and forth
		double Margin, LaneWidth;
		if (!Storage || !CrowdLaneRouting::NearestLaneDirection(*Storage, Location, LaneDirection, &Margin, &LaneWidth)) continue;
		// Right between a two-way belt's two ways (within a share of the lane's own width): on neither, or an agent there
		// would be carried one way then the other as it sways across the line
		if (Margin < Tuning.Belts.BeltDeadBandShare * LaneWidth) continue;
		OutVelocity = LaneDirection * Zone.BuiltSettings.BeltCmPerSecond;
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
	FScopeLock Lock(&FlowLock);
	Zone.BuiltSettings = Zone.Settings;
	// Turned (or rebuilt for another reason): a fresh start its new way
	CrowdZoneFlow::OnBuilt(Zone.Alternating, Direction, Zone.BuiltDirection, GetWorld()->GetTimeSeconds());
	Zone.BuiltDirection = Direction;
}

