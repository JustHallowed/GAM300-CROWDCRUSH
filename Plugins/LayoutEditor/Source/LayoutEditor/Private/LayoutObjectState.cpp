#include "LayoutObjectState.h"
#include "BaseWaypoint.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdReplayTypes.h"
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
		if (!AreSameSteps(Steps, Spawner->controllers)) {
			Steps = Spawner->controllers;
			bChanged = true;
		}
	}
	return bChanged;
}

void FLayoutObjectState::ApplyTo(AActor& Actor) const {
	Actor.SetActorTransform(Transform);
	ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor);
	if (Waypoint && Waypoint->WaypointSets != WaypointSets) {
		Waypoint->SetWaypointSets(WaypointSets);	// It has started: leaves its sets and joins these
	}
	if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor); Gate && Gate->PlaneSize != PlaneSize) {
		Gate->SetPlaneSize(PlaneSize);
	}
	if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
		ApplySpawnerSettings(*Spawner);
		// Its Tick redraws the area, but doesn't run while paused
		Spawner->UpdateSpawnAreaDisplay();
	}
}

void FLayoutObjectState::ApplyBeforeBeginPlay(AActor& Actor) const {
	// Steps of other spawners find it again by this name (if nothing has taken it since)
	if (ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor)) {
		Waypoint->WaypointName = WaypointName;
		Waypoint->SetWaypointSets(WaypointSets);	// Joined in BeginPlay, so a copy is in the same sets as the original
	}
	if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
		ApplySpawnerSettings(*Spawner);
	}
}

void FLayoutObjectState::ApplySpawnerSettings(ASpawnerWaypoint& Spawner) const {
	Spawner.batchCount = BatchCount;
	Spawner.spawnDelay = SpawnDelay;
	Spawner.spawnLength = SpawnLength;
	Spawner.spawnWidth = SpawnWidth;
	Spawner.personality = Cast<UCrowdPersonalityProfile>(Personality.TryLoad());
	Spawner.controllers = Steps;
}

void FLayoutObjectState::Serialize(FArchive& Ar) {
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
}

bool FLayoutObjectState::operator==(const FLayoutObjectState& Other) const {
	// The same fields as Refresh
	return AreSameTransforms(Transform, Other.Transform) && WaypointName == Other.WaypointName
		&& WaypointSets == Other.WaypointSets && PlaneSize == Other.PlaneSize && BatchCount == Other.BatchCount && SpawnDelay == Other.SpawnDelay
		&& SpawnLength == Other.SpawnLength && SpawnWidth == Other.SpawnWidth && Personality == Other.Personality
		&& AreSameSteps(Steps, Other.Steps);
}
