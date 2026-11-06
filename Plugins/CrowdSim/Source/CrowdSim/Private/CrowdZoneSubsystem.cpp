#include "CrowdZoneSubsystem.h"
#include "CrowdZoneQueryFilter.h"
#include "MassEntitySubsystem.h"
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

// Zones built (Log) and why each route took a lane or not (Verbose: Log LogCrowdZones Verbose)
DEFINE_LOG_CATEGORY_STATIC(LogCrowdZones, Log, All);

namespace CrowdZones {
	// Marks the lane profiles made here, so their IDs never match a hand-made profile's
	constexpr uint32 ProfileIdTag{ 0xC0DEC0DE };

	// Centre-line points closer than this (cm) to the one before are dropped
	constexpr double MinPointSpacing{ 1. };

	// An agent this far (cm) into a zone from the end it would go in by is at its entrance, not in it: a zone closed to its
	// way doesn't let it through (deeper in, it's let out, or it would be stuck)
	constexpr double EntranceDepth{ 200. };

	// Zones closed to an agent that one route goes round at most (each one more path search)
	constexpr int32 MaxClosedZonesPerRoute{ 4 };

	// A navmesh path (null if there's none, or it has fewer than 2 points), maybe partial
	FNavPathSharedPtr FindNavPath(const ANavigationData& NavData, const FNavAgentProperties& Agent, const FVector& From, const FVector& To,
		const FSharedConstNavQueryFilter& Filter, const UObject* Querier) {
		const FPathFindingQuery Query(Querier, NavData, From, To, Filter);
		const FPathFindingResult Result{ NavData.FindPath(Agent, Query) };
		if (!Result.IsSuccessful()) return nullptr;
		Result.Path->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
		return Result.Path->GetPathPoints().Num() >= 2 ? Result.Path : nullptr;
	}

	// A navmesh path's points
	TArray<FVector> PathPoints(const FNavigationPath& Path) {
		TArray<FVector> Points;
		for (const FNavPathPoint& Point : Path.GetPathPoints()) Points.Add(Point.Location);
		return Points;
	}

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
}

void UCrowdZoneSubsystem::Deinitialize() {
	// The world is going: its actors with it (their EndPlay unregistered the data). Only the settings need restoring
	Zones.Reset();
	NewZones.Reset();
	ChangedZones.Reset();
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
	for (const int32 ZoneId : ChangedZones) {
		FCrowdZone* Zone{ Zones.Find(ZoneId) };
		if (!Zone) continue;
		LaneClaims.DropZone(ZoneId);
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
	NumBeltZones = NumAlternatingZones = 0;
	for (const TPair<int32, FCrowdZone>& Zone : Zones) {
		if (Zone.Value.bRemoved) continue;
		if (Zone.Value.BuiltSettings.BeltCmPerSecond > 0.f) ++NumBeltZones;
		if (Zone.Value.BuiltSettings.Flow == ECrowdLaneFlow::Alternating) ++NumAlternatingZones;
	}

	// Walking agents' routes were made with the old lanes: they plan again (spread out, like after a navmesh rebuild)
	if (!bRoutesChanged) return;
	bRoutesChanged = false;
	if (UWaypointHandlerSubsystem* Waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() }) Waypoints->NotifyRoutesChanged();
}

int32 UCrowdZoneSubsystem::GetLaneLoad(int32 ZoneId, int32 LaneIndex, FMassEntityHandle Except) const {
	return LaneClaims.Load({ ZoneId, LaneIndex }, GetWorld()->GetTimeSeconds(), Except);
}

void UCrowdZoneSubsystem::LaneCounts(float Width, int32& OutForward, int32& OutBackward, ECrowdLaneFlow Flow) {
	const int32 Fit{ FMath::FloorToInt32((Width - 2.f * WallClearance) / LaneWidth) };
	if (Flow != ECrowdLaneFlow::TwoWay) {
		OutForward = FMath::Max(Fit, 1);
		OutBackward = 0;
		return;
	}
	const int32 Lanes{ FMath::Max(Fit, 2) };
	OutForward = (Lanes + 1) / 2;
	OutBackward = Lanes - OutForward;
}

TArray<FVector> UCrowdZoneSubsystem::CleanLine(TConstArrayView<FVector> CentreLine) {
	TArray<FVector> Line;
	for (const FVector& Point : CentreLine) {
		if (Line.IsEmpty() || FVector::Dist2D(Line.Last(), Point) >= CrowdZones::MinPointSpacing) Line.Add(Point);
	}
	return Line;
}

FZoneLaneProfileRef UCrowdZoneSubsystem::GetLaneProfile(int32 Forward, int32 Backward) {
	// Added for this world only: Deinitialize takes them out again, so they never reach a saved config
	TArray<FZoneLaneProfile>* Profiles{ CrowdZones::GetSettingsProfiles() };
	if (!ensureMsgf(Profiles, TEXT("UZoneGraphSettings::LaneProfiles not found: corridor lanes can't be made"))) return {};

	const FGuid Id{ CrowdZones::ProfileIdTag, uint32(Forward), uint32(Backward), uint32(LaneWidth) };
	if (const FZoneLaneProfile* Existing{ Profiles->FindByPredicate([&Id](const FZoneLaneProfile& Profile) { return Profile.ID == Id; }) }) {
		return FZoneLaneProfileRef(*Existing);
	}

	// Profile lanes go from the right of the line's direction to its left: the backward lanes on its right, the forward
	// ones on its left, so walkers both ways keep left (as in Singapore)
	FZoneLaneProfile Profile;
	Profile.ID = Id;
	Profile.Name = *FString::Printf(TEXT("CrowdLanes_%d_%d"), Forward, Backward);
	for (int32 i{}; i < Backward + Forward; ++i) {
		FZoneLaneDesc& Lane{ Profile.Lanes.AddDefaulted_GetRef() };
		Lane.Width = LaneWidth;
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

ECrowdZoneAccess UCrowdZoneSubsystem::CheckAccess(int32 ZoneId, int32 Direction, FMassEntityHandle Agent, bool bRouteEndsInZone, double Now) {
	FCrowdZone* Zone{ Zones.Find(ZoneId) };
	if (!Zone || Zone->bRemoved) return ECrowdZoneAccess::Allowed;
	// Going through it on its last route counts as in it; others in it are those heading into it or standing in it
	const bool bInIt{ bRouteEndsInZone || LaneClaims.IsInZone(Agent, ZoneId, Now) };
	const int32 Claimed{ LaneClaims.ZoneLoad(ZoneId, Now, Agent) };
	FScopeLock Lock(&FlowLock);
	const ECrowdZoneAccess Access{ CrowdZoneFlow::DecideAccess(Zone->BuiltSettings, Zone->BuiltDirection, Zone->Alternating, Direction, bInIt,
		FMath::Max(Claimed, Zone->AgentsInside), Now) };
	UE_CLOG(Access == ECrowdZoneAccess::Wait, LogCrowdZones, Verbose, TEXT("Zone %d waits: way %d, %d claimed, %d standing in it, waited since %.1f (now %.1f)%s"),
		ZoneId, Zone->Alternating.Direction, Claimed, Zone->AgentsInside, Zone->Alternating.OppositeWaitingSince, Now,
		Zone->Alternating.bSwitchRequested ? TEXT(", switching") : TEXT(""));
	return Access;
}

void UCrowdZoneSubsystem::CountAgents(TConstArrayView<FVector> Locations) {
	FScopeLock Lock(&FlowLock);
	for (TPair<int32, FCrowdZone>& Pair : Zones) {
		FCrowdZone& Zone{ Pair.Value };
		Zone.AgentsInside = 0;
		if (Zone.bRemoved || Zone.BuiltSettings.Flow != ECrowdLaneFlow::Alternating) continue;
		// Not those at its entrances: agents waiting there are nudged about by the crowd (moving, but not going through),
		// and one walking out that close is nearly out (agents coming in have claims)
		for (const FVector& Location : Locations) {
			if (CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Location)
				&& CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Location, 1) > CrowdZones::EntranceDepth
				&& CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Location, -1) > CrowdZones::EntranceDepth) {
				++Zone.AgentsInside;
			}
		}
	}
}

void UCrowdZoneSubsystem::SwitchAlternatingZones() {
	FScopeLock Lock(&FlowLock);
	for (TPair<int32, FCrowdZone>& Zone : Zones) {
		FCrowdAlternatingState& State{ Zone.Value.Alternating };
		// Asked and not turned yet (it stays asked until its lanes are rebuilt, so nobody new gets in meanwhile)
		if (Zone.Value.BuiltSettings.Flow != ECrowdLaneFlow::Alternating || !State.bSwitchRequested || State.Direction != Zone.Value.BuiltDirection) continue;
		State.Direction = -State.Direction;
		ChangedZones.Add(Zone.Key);
		UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d switches way (now %d)"), Zone.Key, State.Direction);
	}
}

bool UCrowdZoneSubsystem::GetBeltVelocity(const FVector& Location, const FVector& Heading, FVector& OutVelocity) const {
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || Zone.BuiltSettings.BeltCmPerSecond <= 0.f) continue;
		FVector Tangent;
		if (!CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Location, &Tangent)) continue;
		int32 Way{ Zone.BuiltDirection };
		if (Zone.BuiltSettings.Flow == ECrowdLaneFlow::TwoWay) {
			// Each way's belt carries those heading its way; someone heading across it isn't on either
			const double Along{ FVector::DotProduct(Heading.GetSafeNormal2D(), Tangent.GetSafeNormal2D()) };
			if (FMath::Abs(Along) < 0.3) continue;
			Way = Along > 0. ? 1 : -1;
		}
		OutVelocity = Tangent * (Way * Zone.BuiltSettings.BeltCmPerSecond);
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
	if (Zone.Settings.Flow == ECrowdLaneFlow::Alternating) {
		FScopeLock Lock(&FlowLock);
		// Made alternating just now: it starts along its line
		if (Zone.BuiltSettings.Flow != ECrowdLaneFlow::Alternating) Zone.Alternating = FCrowdAlternatingState();
		Direction = Zone.Alternating.Direction;
	}
	int32 Forward, Backward;
	LaneCounts(Zone.Width, Forward, Backward, Zone.Settings.Flow);
	if (Direction < 0) Swap(Forward, Backward);
	const FZoneLaneProfileRef Profile{ GetLaneProfile(Forward, Backward) };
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

bool UCrowdZoneSubsystem::FindZoneHit(TConstArrayView<FVector> Path, TConstArrayView<int32> SkipZones, FCrowdZoneHit& OutHit) const {
	OutHit = {};
	// Sampled once for every zone
	const TArray<FVector> Samples{ CrowdLaneRouting::SamplePath(Path) };
	double FirstAlong{ TNumericLimits<double>::Max() };
	for (const TPair<int32, FCrowdZone>& Zone : Zones) {
		if (SkipZones.Contains(Zone.Key) || !GetStorage(Zone.Key)) continue;
		FCrowdZoneRun Run;
		if (!CrowdLaneRouting::FindZoneRun(Samples, Zone.Value.BuiltCentreLine, Zone.Value.BuiltWidth, Run)) continue;
		// The zone the path reaches first
		const double Along{ CrowdLaneRouting::DistanceAlong(Path, Run.PathIn) };
		if (Along >= FirstAlong) continue;
		FirstAlong = Along;
		OutHit.ZoneId = Zone.Key;
		OutHit.Run = Run;
	}
	if (OutHit.ZoneId == INDEX_NONE) return false;
	OutHit.Lanes = CrowdLaneRouting::LanesForRun(OutHit.Run, *GetStorage(OutHit.ZoneId));
	for (FCrowdLaneCrossing& Crossing : OutHit.Lanes) Crossing.ZoneId = OutHit.ZoneId;
	return true;
}

bool UCrowdZoneSubsystem::FindLaneCrossings(TConstArrayView<FVector> Path, TConstArrayView<int32> SkipZones, TArray<FCrowdLaneCrossing>& OutBestFirst) const {
	FCrowdZoneHit Hit;
	OutBestFirst.Reset();
	if (FindZoneHit(Path, SkipZones, Hit)) OutBestFirst = MoveTemp(Hit.Lanes);
	return !OutBestFirst.IsEmpty();
}

ECrowdRouteResult UCrowdZoneSubsystem::BuildRoute(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath,
	const FVector& End, const FNavCorridorParams& Params, FNavCorridor& OutCorridor, FNavPathSharedPtr& OutNavPath) {
	OutCorridor.Reset();
	OutNavPath.Reset();
	if (NavPath.GetPathPoints().IsEmpty()) return ECrowdRouteResult::NoRoute;
	const double Now{ GetWorld()->GetTimeSeconds() };
	UE_LOG(LogCrowdZones, Verbose, TEXT("Route from %s: %d path points, %d zones"), *NavPath.GetPathPoints()[0].Location.ToCompactString(),
		NavPath.GetPathPoints().Num(), Zones.Num());

	// Along the path; if it goes through a zone closed to it, the path again without that zone (and any closed before)
	TArray<int32> Closed;
	FSharedConstNavQueryFilter Filter{ NavData.GetDefaultQueryFilter() };
	const FNavigationPath* Path{ &NavPath };
	for (int32 Attempt{}; Attempt <= CrowdZones::MaxClosedZonesPerRoute; ++Attempt) {
		const FRouteAttempt Route{ PlanAlong(NavData, Agent, *Path, End, Params, Filter, Closed, Now, OutCorridor) };
		if (Route.bPlanned) {
			// The agent's lanes now (none if it walks the navmesh all the way), in place of its last route's
			LaneClaims.Claim(Agent.Entity, Route.Taken, Now);
			return ECrowdRouteResult::Planned;
		}
		if (Route.ClosedZone == INDEX_NONE) return ECrowdRouteResult::NoRoute;

		Closed.Add(Route.ClosedZone);
		TArray<FCrowdZoneQueryFilter::FZone> Excluded;
		for (const int32 ZoneId : Closed) {
			if (const FCrowdZone* Zone{ Zones.Find(ZoneId) }) Excluded.Add({ Zone->BuiltCentreLine, Zone->BuiltWidth });
		}
		Filter = FCrowdZoneQueryFilter::Make(NavData, MoveTemp(Excluded));
		const FNavPathSharedPtr Round{ CrowdZones::FindNavPath(NavData, Agent.Properties, NavPath.GetPathPoints()[0].Location, End, Filter, this) };
		// No way round (or only one stopping short of where it was going): wait
		if (!Round || (Round->IsPartial() && !NavPath.IsPartial())) {
			UE_LOG(LogCrowdZones, Verbose, TEXT("No way round zone %d: blocked for now"), Route.ClosedZone);
			return ECrowdRouteResult::Blocked;
		}
		// The zones are left out by their polygons' centres: a large polygon reaching into one can still take the path along it
		const TArray<FVector> Samples{ CrowdLaneRouting::SamplePath(CrowdZones::PathPoints(*Round)) };
		for (const int32 ZoneId : Closed) {
			const FCrowdZone* Zone{ Zones.Find(ZoneId) };
			FCrowdZoneRun Run;
			if (Zone && CrowdLaneRouting::FindZoneRun(Samples, Zone->BuiltCentreLine, Zone->BuiltWidth, Run)) {
				UE_LOG(LogCrowdZones, Verbose, TEXT("The way round still goes along zone %d: blocked for now"), ZoneId);
				return ECrowdRouteResult::Blocked;
			}
		}
		OutNavPath = Round;
		Path = OutNavPath.Get();
		UE_LOG(LogCrowdZones, Verbose, TEXT("Going round zone %d"), Route.ClosedZone);
	}
	return ECrowdRouteResult::Blocked;
}

UCrowdZoneSubsystem::FRouteAttempt UCrowdZoneSubsystem::PlanAlong(const ANavigationData& NavData, const FCrowdRouteAgent& Agent,
	const FNavigationPath& NavPath, const FVector& End, const FNavCorridorParams& Params, const FSharedConstNavQueryFilter& Filter,
	TConstArrayView<int32> Closed, double Now, FNavCorridor& OutCorridor) {
	OutCorridor.Reset();
	FRouteAttempt Attempt;
	const auto AppendNavmesh = [&](const FNavigationPath& Path) {
		FNavCorridor Piece;
		Piece.BuildFromPath(Path, Filter, Params);
		CrowdLaneRouting::AppendPortals(Piece.Portals, OutCorridor);
	};
	// Navmesh paths to and from lanes keep out of the zones closed to the agent too
	const auto FindPath = [&](const FVector& From, const FVector& To) {
		return CrowdZones::FindNavPath(NavData, Agent.Properties, From, To, Filter, this);
	};
	// The route's ends: an agent in a zone, or going to a place in one, is let through it whichever way
	const FVector Start{ NavPath.GetPathPoints()[0].Location };
	// A lane stretch walkable on the navmesh in straight lines (an obstacle placed in the zone blocks the lanes it crosses)
	const auto IsClear = [&](TConstArrayView<FVector> Points) {
		FVector Hit;
		for (int32 i{}; i + 1 < Points.Num(); ++i) {
			if (NavData.Raycast(Points[i], Points[i + 1], Hit, NavData.GetDefaultQueryFilter(), this)) return false;
		}
		return true;
	};

	// Along the navmesh path until it runs along a zone; the navmesh up to a clear lane there, the lane, then on from where
	// it leaves it. A zone none of whose lanes can be taken is walked on the navmesh (and not looked at again)
	TArray<int32> UsedZones{ Closed };
	FNavPathSharedPtr Remaining;	// owns the path Current points into, after the first lane
	const FNavigationPath* Current{ &NavPath };
	double WalkedBefore{};	// how far the route has gone up to Current's start
	FCrowdZoneHit Hit;
	while (UsedZones.Num() - Closed.Num() < CrowdLaneRouting::MaxZonesPerRoute && FindZoneHit(CrowdZones::PathPoints(*Current), UsedZones, Hit)) {
		UsedZones.Add(Hit.ZoneId);
		// Its way through the zone may be closed to it (one-way the other way, an alternating zone going the other way)
		const FCrowdZone& Zone{ Zones[Hit.ZoneId] };
		// Starting in it counts only past its entrance: those waiting there get pushed a little way in, and would otherwise
		// all be let through, so it never empties
		const bool bEndInIt{ (CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Start)
				&& CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Start, Hit.Run.Direction) > CrowdZones::EntranceDepth)
			|| CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, End) };
		const ECrowdZoneAccess Access{ CheckAccess(Hit.ZoneId, Hit.Run.Direction, Agent.Entity, bEndInIt, Now) };
		if (Access != ECrowdZoneAccess::Allowed) {
			UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d closed to this way (%d): %s"), Hit.ZoneId, Hit.Run.Direction,
				Access == ECrowdZoneAccess::WrongWay ? TEXT("one-way the other way") : TEXT("going the other way for now"));
			Attempt.ClosedZone = Hit.ZoneId;
			return Attempt;
		}
		if (Hit.Lanes.IsEmpty()) continue;

		const FZoneGraphStorage& Storage{ *GetStorage(Hit.ZoneId) };
		// Cheapest for this agent first: near its path and with few other agents heading into it (its own last route's
		// claims don't count: they're about to be replaced)
		CrowdLaneRouting::SortByCost(Hit.Lanes,
			[this, &Agent](const FCrowdLaneCrossing& Crossing) { return GetLaneLoad(Crossing.ZoneId, Crossing.LaneIndex, Agent.Entity); },
			Agent.LanePreference);
		for (const FCrowdLaneCrossing& Crossing : Hit.Lanes) {
			const TArray<FVector> Stretch{ CrowdLaneRouting::StretchPoints(Storage, Crossing) };
			if (!IsClear(Stretch)) {
				UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d lane %d: stretch %s to %s not clear on the navmesh"), Crossing.ZoneId, Crossing.LaneIndex,
					*Crossing.Entry.ToCompactString(), *Crossing.Exit.ToCompactString());
				continue;
			}
			// Partial paths stop short of where they were asked to go: a lane they don't reach isn't taken (leaving it may
			// be partial only if the whole route was)
			const FNavPathSharedPtr ToLane{ FindPath(Current->GetPathPoints()[0].Location, Crossing.Entry) };
			const FNavPathSharedPtr FromLane{ ToLane && !ToLane->IsPartial() ? FindPath(Crossing.Exit, End) : nullptr };
			if (!FromLane || (FromLane->IsPartial() && !NavPath.IsPartial())) {
				UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d lane %d: can't be %s on the navmesh"), Crossing.ZoneId, Crossing.LaneIndex,
					!ToLane || ToLane->IsPartial() ? TEXT("reached") : TEXT("left"));
				continue;
			}
			UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d lane %d taken (%d others heading into it), %s to %s"), Crossing.ZoneId, Crossing.LaneIndex,
				GetLaneLoad(Crossing.ZoneId, Crossing.LaneIndex, Agent.Entity), *Crossing.Entry.ToCompactString(), *Crossing.Exit.ToCompactString());
			// On the lane until it should be through: the route so far, the walk to the lane, along it
			const double ToLaneLength{ ToLane->GetLength() };
			const double StretchLength{ CrowdLaneRouting::Length(Stretch) };
			Attempt.Taken.Add({ { Crossing.ZoneId, Crossing.LaneIndex },
				Now + CrowdLaneRouting::ClaimSeconds(WalkedBefore, ToLaneLength, StretchLength, Agent.Speed) });
			WalkedBefore += ToLaneLength + StretchLength;
			AppendNavmesh(*ToLane);
			// Joined and left where the navmesh paths end and start (on the navmesh, a little above the lane), so the route
			// has one portal there, not two at different heights
			FCrowdLaneCrossing Joined{ Crossing };
			Joined.Entry = ToLane->GetPathPoints().Last().Location;
			Joined.Exit = FromLane->GetPathPoints()[0].Location;
			CrowdLaneRouting::AppendLaneStretch(Storage, Joined, OutCorridor);
			Remaining = FromLane;
			Current = Remaining.Get();
			break;
		}
	}
	AppendNavmesh(*Current);
	Attempt.bPlanned = OutCorridor.IsValid();
	return Attempt;
}
