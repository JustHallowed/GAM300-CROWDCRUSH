#include "LayoutObjectState.h"
#include "BaseWaypoint.h"
#include "CrowdEscalator.h"
#include "CrowdLaneZone.h"
#include "CrowdLiftActor.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdReplayTypes.h"
#include "DensityArea.h"
#include "ThroughputTrigger.h"

namespace {
	//Small changes may not be a change, can be due to decimals numbers changes by 0.000001. so need this tolerance to check is it a actual change or not
	constexpr double LocationTolerance = 1e-3;	//about 0.001 cm
	constexpr double RotationTolerance = 1e-5;	//about 0.001 degree
	constexpr double ScaleTolerance = 1e-4;		//about 0.01% size difference

	bool AreSameTransforms(const FTransform& A, const FTransform& B) {
		return A.GetLocation().Equals(B.GetLocation(), LocationTolerance) && A.GetRotation().Equals(B.GetRotation(), RotationTolerance)
			&& A.GetScale3D().Equals(B.GetScale3D(), ScaleTolerance);
	}

	//Compared by reflection, so a field added to the step struct (all are UPROPERTYs) is compared too
	bool AreSameSteps(const TArray<FControllerEntry>& A, const TArray<FControllerEntry>& B) {
		if (A.Num() != B.Num()) {
			return false;
		}
		const UScriptStruct* StepStruct = StaticStruct<FControllerEntry>();
		for (int32 Index = 0; Index < A.Num(); ++Index) {
			if (!StepStruct->CompareScriptStruct(&A[Index], &B[Index], PPF_None)) {
				return false;
			}
		}
		return true;
	}

	// Field = Value if they differ; returns true if they did. Compared first so nothing is allocated when they're equal.
	template <typename T>
	bool SetIfDifferent(T& Field, const T& Value) {
		if (Field == Value) {
			return false;
		}
		Field = Value;
		return true;
	}
}

bool FLayoutObjectState::Refresh(const AActor& Actor) {
	bool bChanged = false;
	const FTransform& ActorTransform = Actor.GetActorTransform();
	if (!AreSameTransforms(Transform, ActorTransform)) {
		Transform = ActorTransform;
		bChanged = true;
	}
	if (const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor)) {
		bChanged |= SetIfDifferent(WaypointName, Waypoint->GetWaypointName());
		bChanged |= SetIfDifferent(WaypointSets, Waypoint->WaypointSets);
		bChanged |= SetIfDifferent(ArrivalArea, FVector2D(Waypoint->despawnLength, Waypoint->despawnWidth));
		bChanged |= SetIfDifferent(ArrivalTolerance, Waypoint->arrivalTolerance);
	}
	if (const AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor)) {
		bChanged |= SetIfDifferent(PlaneSize, Gate->PlaneSize);
	}
	if (const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
		bChanged |= SetIfDifferent(BatchCount, Spawner->batchCount);
		bChanged |= SetIfDifferent(SpawnDelay, Spawner->spawnDelay);
		bChanged |= SetIfDifferent(SpawnLength, Spawner->spawnLength);
		bChanged |= SetIfDifferent(SpawnWidth, Spawner->spawnWidth);
		bChanged |= SetIfDifferent(Personality, FSoftObjectPath(Spawner->personality.Get()));
		TArray<TPair<FSoftObjectPath, float>> Mix;
		// Entries whose profile is gone are not kept (as saving and loading drop them), or the state would differ from itself after a round trip
		for (const FPersonalityMixEntry& Entry : Spawner->personalityMix) {
			if (Entry.Profile) Mix.Emplace(FSoftObjectPath(Entry.Profile.Get()), Entry.Weight);
		}
		if (Mix != PersonalityMix) {
			PersonalityMix = MoveTemp(Mix);
			bChanged = true;
		}
		if (!AreSameSteps(Steps, Spawner->controllers)) {
			Steps = Spawner->controllers;
			bChanged = true;
		}
	}
	if (const ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(&Actor)) {
		bChanged |= SetIfDifferent(LaneFlow, Zone->Flow);
		bChanged |= SetIfDifferent(bFlowMandatory, Zone->bFlowMandatory);
		bChanged |= SetIfDifferent(LaneCount, Zone->LaneCount);
		bChanged |= SetIfDifferent(BeltSpeed, Zone->BeltSpeed);
		bChanged |= SetIfDifferent(MaxHoldSeconds, Zone->MaxHoldSeconds);
		bChanged |= SetIfDifferent(MaxAgentsInside, Zone->MaxAgentsInside);
	}
	if (const ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(&Actor)) {
		bChanged |= SetIfDifferent(bEscalatorDown, Escalator->bRunsDown);
	}
	if (const ACrowdLift* Lift = Cast<ACrowdLift>(&Actor)) {
		bChanged |= SetIfDifferent(LiftStops, Lift->StopCount);
		bChanged |= SetIfDifferent(LiftSpacing, Lift->StopSpacingMetres);
		bChanged |= SetIfDifferent(LiftSpeed, Lift->SpeedMetresPerSecond);
		bChanged |= SetIfDifferent(LiftRearDoors, Lift->RearDoorStops);
	}
	if (const ADensityArea* DensityArea = Cast<ADensityArea>(&Actor)) {
		bChanged |= SetIfDifferent(DensityAreaType, DensityArea->AreaType);
	}
	return bChanged;
}

void FLayoutObjectState::ApplyTo(AActor& Actor) const {
	Actor.SetActorTransform(Transform);
	ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor);
	if (Waypoint) {
		if (Waypoint->WaypointSets != WaypointSets) {
			Waypoint->SetWaypointSets(WaypointSets);	// It has started: leaves its sets and joins these
		}
		ApplyArrivalSettings(*Waypoint);
	}
	if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor); Gate && Gate->PlaneSize != PlaneSize) {
		Gate->SetPlaneSize(PlaneSize);
	}
	if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
		ApplySpawnerSettings(*Spawner);
		// Its Tick redraws the area, but doesn't run while paused
		Spawner->UpdateSpawnAreaDisplay();
	}
	if (ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(&Actor)) {
		ApplyLaneZoneSettings(*Zone);
	}
	if (ACrowdLift* Lift = Cast<ACrowdLift>(&Actor)) {
		ApplyLiftSettings(*Lift);
	}
	if (ADensityArea* DensityArea = Cast<ADensityArea>(&Actor); DensityArea && DensityArea->AreaType != DensityAreaType) {
		DensityArea->SetAreaType(DensityAreaType);
	}
}

void FLayoutObjectState::ApplyBeforeBeginPlay(AActor& Actor) const {
	// Steps of other spawners find it again by this name (if nothing has taken it since)
	if (ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor)) {
		Waypoint->WaypointName = WaypointName;
		Waypoint->SetWaypointSets(WaypointSets);	// Joined in BeginPlay, so a copy is in the same sets as the original
		ApplyArrivalSettings(*Waypoint);
	}
	if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
		ApplySpawnerSettings(*Spawner);
	}
	// Before BeginPlay, so its lanes are first built with them (as loading a layout does)
	if (ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(&Actor)) {
		ApplyLaneZoneSettings(*Zone);
	}
	// Before BeginPlay, so its links are first made with them
	if (ACrowdLift* Lift = Cast<ACrowdLift>(&Actor)) {
		ApplyLiftSettings(*Lift);
	}
	if (ADensityArea* DensityArea = Cast<ADensityArea>(&Actor)) {
		DensityArea->SetAreaType(DensityAreaType);
	}
}

void FLayoutObjectState::ApplyLiftSettings(ACrowdLift& Lift) const {
	if (Lift.StopCount != LiftStops || !FMath::IsNearlyEqual(Lift.StopSpacingMetres, LiftSpacing)) {
		Lift.SetStops(LiftStops, LiftSpacing);
	}
	if (!FMath::IsNearlyEqual(Lift.SpeedMetresPerSecond, LiftSpeed)) {
		Lift.SetSpeed(LiftSpeed);
	}
	// After its floors (the bits are for those)
	if (Lift.RearDoorStops != LiftRearDoors) {
		Lift.SetRearDoorStops(LiftRearDoors);
	}
}

void FLayoutObjectState::ApplyArrivalSettings(ABaseWaypoint& Waypoint) const {
	Waypoint.SetArrivalArea(float(ArrivalArea.X), float(ArrivalArea.Y));
	Waypoint.SetArrivalTolerance(ArrivalTolerance);
}

void FLayoutObjectState::ApplySpawnerSettings(ASpawnerWaypoint& Spawner) const {
	Spawner.batchCount = BatchCount;
	Spawner.spawnDelay = SpawnDelay;
	Spawner.spawnLength = SpawnLength;
	Spawner.spawnWidth = SpawnWidth;
	Spawner.personality = Cast<UCrowdPersonalityProfile>(Personality.TryLoad());
	Spawner.personalityMix.Reset();
	for (const TPair<FSoftObjectPath, float>& Entry : PersonalityMix) {
		if (UCrowdPersonalityProfile* Profile = Cast<UCrowdPersonalityProfile>(Entry.Key.TryLoad())) {
			FPersonalityMixEntry& Added = Spawner.personalityMix.AddDefaulted_GetRef();
			Added.Profile = Profile;
			Added.Weight = FMath::IsFinite(Entry.Value) ? FMath::Clamp(Entry.Value, 0.f, 100.f) : 0.f;
		}
	}
	Spawner.controllers = Steps;
}

void FLayoutObjectState::ApplyLaneZoneSettings(ACrowdLaneZone& Zone) const {
	// Each setter restarts its settle time (its lanes are rebuilt once it settles), so only what differs is set
	if (Zone.LaneCount != LaneCount) {
		Zone.SetLaneCount(LaneCount);
	}
	if (Zone.MaxAgentsInside != MaxAgentsInside) {
		Zone.SetMaxAgentsInside(MaxAgentsInside);
	}
	if (Zone.Flow != LaneFlow || Zone.bFlowMandatory != bFlowMandatory || Zone.BeltSpeed != BeltSpeed || Zone.MaxHoldSeconds != MaxHoldSeconds) {
		Zone.SetSettings(LaneFlow, bFlowMandatory, BeltSpeed, MaxHoldSeconds);
	}
	if (ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(&Zone)) {
		Escalator->SetRunsDown(bEscalatorDown);	// Does nothing if it already runs that way
	}
}

void FLayoutObjectState::Serialize(FArchive& Ar, int32 FileVersion) {
	FString PersonalityPath = Personality.ToString();
	Ar << Transform << WaypointName;
	ReplayArchive::SerializeArray(Ar, WaypointSets, sizeof(int32));
	Ar << PlaneSize << BatchCount << SpawnDelay << SpawnLength << SpawnWidth << PersonalityPath;

	TArray<FControllerEntryPaths> StepPaths;
	if (Ar.IsSaving()) {
		for (const FControllerEntry& Step : Steps) {
			StepPaths.Add(FControllerEntryPaths::FromEntry(Step));
		}
	}
	ReplayArchive::SerializeSteps(Ar, StepPaths);
	if (Ar.IsLoading() && !Ar.IsError()) {
		Personality = FSoftObjectPath(PersonalityPath);
		Steps.Reset();
		for (const FControllerEntryPaths& Step : StepPaths) {
			FControllerEntry Entry;
			if (Step.ToEntry(Entry)) {
				Steps.Add(MoveTemp(Entry));
			}
		}
	}
	// Format 2: lane zones' settings (escalators, gantries), so a replay puts them back as they were
	if (FileVersion >= 2) {
		uint8 Flow = uint8(LaneFlow);
		Ar << Flow << bFlowMandatory << LaneCount << BeltSpeed << MaxHoldSeconds << MaxAgentsInside << bEscalatorDown;
		if (Ar.IsLoading()) {
			LaneFlow = ECrowdLaneFlow(FMath::Min<uint8>(Flow, uint8(ECrowdLaneFlow::Alternating)));
		}
	}
	// Format 3: waypoints' arrival area and arrival tolerance (older files keep the defaults)
	if (FileVersion >= 3) {
		Ar << ArrivalArea << ArrivalTolerance;
	}
	// Format 4: Density Areas' kind of area (older files keep the default)
	if (FileVersion >= 4) {
		uint8 AreaType = uint8(DensityAreaType);
		Ar << AreaType;
		if (Ar.IsLoading()) {
			DensityAreaType = EFruinAreaType(FMath::Min<uint8>(AreaType, uint8(FruinAreaTypeCount - 1)));
		}
	}
	// Format 5: lifts' floors, spacing and speed (older files keep the defaults)
	if (FileVersion >= 5) {
		Ar << LiftStops << LiftSpacing << LiftSpeed;
	}
	// Format 6: which of a lift's floors open at the back
	if (FileVersion >= 6) {
		Ar << LiftRearDoors;
	}
	// Format 7: a spawner's mixed personalities (older files: not mixed)
	if (FileVersion >= 7) {
		ReplayArchive::SerializeArray(Ar, PersonalityMix, sizeof(int32) + sizeof(float), [](FArchive& EntryAr, TPair<FSoftObjectPath, float>& Entry) {
			FString Path = Entry.Key.ToString();
			EntryAr << Path << Entry.Value;
			if (EntryAr.IsLoading()) Entry.Key = FSoftObjectPath(Path);
		});
	}
}

bool FLayoutObjectState::operator==(const FLayoutObjectState& Other) const {
	// The same fields as Refresh
	return AreSameTransforms(Transform, Other.Transform) && WaypointName == Other.WaypointName
		&& WaypointSets == Other.WaypointSets && ArrivalArea == Other.ArrivalArea && ArrivalTolerance == Other.ArrivalTolerance
		&& PlaneSize == Other.PlaneSize && BatchCount == Other.BatchCount && SpawnDelay == Other.SpawnDelay
		&& SpawnLength == Other.SpawnLength && SpawnWidth == Other.SpawnWidth && Personality == Other.Personality && PersonalityMix == Other.PersonalityMix
		&& AreSameSteps(Steps, Other.Steps) && LaneFlow == Other.LaneFlow && bFlowMandatory == Other.bFlowMandatory
		&& LaneCount == Other.LaneCount && BeltSpeed == Other.BeltSpeed && MaxHoldSeconds == Other.MaxHoldSeconds
		&& MaxAgentsInside == Other.MaxAgentsInside && bEscalatorDown == Other.bEscalatorDown
		&& LiftStops == Other.LiftStops && LiftSpacing == Other.LiftSpacing && LiftSpeed == Other.LiftSpeed && LiftRearDoors == Other.LiftRearDoors && DensityAreaType == Other.DensityAreaType;
}
