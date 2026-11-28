#include "LayoutObjectState.h"
#include "BaseWaypoint.h"
#include "CrowdEscalator.h"
#include "CrowdLaneZone.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdLiftActor.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdReplayTypes.h"
#include "DensityArea.h"
#include "ThroughputTrigger.h"
#include "AI/NavigationSystemBase.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "LayoutEditorSystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogLayoutObjectState, Log, All);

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

const FName FLayoutObjectState::FromFloorplanTag(TEXT("FromFloorplan"));

void FLayoutObjectState::SetFromFloorplan(AActor& Actor, bool bIsFromFloorplan) {
	if (!bIsFromFloorplan) {
		Actor.Tags.Remove(FromFloorplanTag);
		return;
	}
	Actor.Tags.AddUnique(FromFloorplanTag);
	// Filling underneath makes everything under the block solid for the navmesh, down to its bottom: under an upper
	// floor's wall or slab that's the floor below (checked in the game 2026-11-25: no navmesh under a Floor at 6 m)
	UStaticMeshComponent* Mesh = Cast<AStaticMeshActor>(&Actor) ? CastChecked<AStaticMeshActor>(&Actor)->GetStaticMeshComponent() : nullptr;
	if (!Mesh) {
		return;
	}
	const double BottomCm = Actor.GetActorLocation().Z - ULayoutEditorSystem::GetPivotHeightAboveBase(Actor);
	const bool bFillUnderneath = BottomCm <= MaxStepUpCm;
	if (Mesh->bFillCollisionUnderneathForNavmesh != bFillUnderneath) {
		Mesh->bFillCollisionUnderneathForNavmesh = bFillUnderneath;
		if (Mesh->IsRegistered()) {
			FNavigationSystem::UpdateComponentData(*Mesh);	// before registering (loading) it's read when it registers
		}
	}
}

bool FLayoutObjectState::Refresh(const AActor& Actor) {
	bool bChanged = SetIfDifferent(bFromFloorplan, IsFromFloorplan(Actor));
	const FTransform& ActorTransform = Actor.GetActorTransform();
	if (!AreSameTransforms(Transform, ActorTransform)) {
		Transform = ActorTransform;
		bChanged = true;
	}
	if (const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor)) {
		// Case counts: FString's == ignores it, and a rename may only change the case
		if (!WaypointName.Equals(Waypoint->GetWaypointName(), ESearchCase::CaseSensitive)) {
			WaypointName = Waypoint->GetWaypointName();
			bChanged = true;
		}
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
		FGuid ProfileId;
		FSoftObjectPath ProfileAsset;
		GetPersonalityRef(Spawner->personality.Get(), ProfileId, ProfileAsset);
		bChanged |= SetIfDifferent(Personality, ProfileId);
		bChanged |= SetIfDifferent(PersonalityAsset, ProfileAsset);
		// Entries whose profile is gone are not kept (as saving and loading drop them), or the state would differ from itself after a round trip
		bChanged |= SetIfDifferent(PersonalityMix, GetMixRefs(*Spawner));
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

bool FLayoutObjectState::ApplyTo(AActor& Actor) const {
	bool bNameApplied = true;
	Actor.SetActorTransform(Transform);
	SetFromFloorplan(Actor, bFromFloorplan);
	ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor);
	if (Waypoint) {
		// A rename (undo / redo, a replay seek). Refused, changing nothing, while another waypoint holds the name
		if (!WaypointName.IsEmpty() && !WaypointName.Equals(Waypoint->GetWaypointName(), ESearchCase::CaseSensitive)) {
			bNameApplied = Waypoint->SetWaypointName(WaypointName);
		}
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
	return bNameApplied;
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

UCrowdPersonalityProfile* FLayoutObjectState::FindPersonality(const ASpawnerWaypoint& Spawner, bool bWarn) const {
	return ResolvePersonality(Spawner, Personality, PersonalityAsset, bWarn);
}

UCrowdPersonalityProfile* FLayoutObjectState::ResolvePersonality(const ASpawnerWaypoint& Spawner, const FGuid& Id, const FSoftObjectPath& Asset, bool bWarn) {
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(&Spawner);
	bool bDeleted = false;
	UCrowdPersonalityProfile* Profile = Library && Id.IsValid() ? Library->ResolveId(Id, bDeleted) : nullptr;
	if (!Profile && !bDeleted && !Asset.IsNull() && Library) {
		// An id the library doesn't have, or a state holding an asset: by its asset, following its copy's deletion (the asset
		// itself only for a state that held it)
		Profile = Library->ResolveAsset(Asset, bDeleted, /*bAllowAsset*/ !Id.IsValid());
	}
	// Once per id: a seek or a paste may ask again and again
	if (!Profile && Id.IsValid() && bWarn && Library && Library->ShouldWarnMissing(Id)) {
		UE_LOG(LogLayoutObjectState, Warning, TEXT("Spawner %s: personality %s no longer exists, set to None"), *Spawner.GetWaypointName(),
			*Id.ToString(EGuidFormats::DigitsWithHyphens));
	}
	return Profile;
}

TArray<FPersonalityMixRef> FLayoutObjectState::GetMixRefs(const ASpawnerWaypoint& Spawner) {
	TArray<FPersonalityMixRef> Refs;
	for (const FPersonalityMixEntry& Entry : Spawner.personalityMix) {
		if (Entry.Profile) {
			FPersonalityMixRef& Ref = Refs.AddDefaulted_GetRef();
			GetPersonalityRef(Entry.Profile.Get(), Ref.Id, Ref.Asset);
			Ref.Weight = Entry.Weight;
		}
	}
	return Refs;
}

TArray<FPersonalityMixEntry> FLayoutObjectState::FindPersonalityMix(const ASpawnerWaypoint& Spawner, bool bWarn) const {
	TArray<FPersonalityMixEntry> Mix;
	for (const FPersonalityMixRef& Ref : PersonalityMix) {
		if (UCrowdPersonalityProfile* Profile = ResolvePersonality(Spawner, Ref.Id, Ref.Asset, bWarn)) {
			FPersonalityMixEntry& Added = Mix.AddDefaulted_GetRef();
			Added.Profile = Profile;
			Added.Weight = FMath::IsFinite(Ref.Weight) ? FMath::Clamp(Ref.Weight, 0.f, 100.f) : 0.f;
		}
	}
	return Mix;
}

void FLayoutObjectState::GetPersonalityRef(const UCrowdPersonalityProfile* Profile, FGuid& OutId, FSoftObjectPath& OutAsset) {
	const bool bLibraryCopy = Profile && Profile->IsLibraryCopy();
	OutId = bLibraryCopy ? Profile->Id : FGuid();
	if (!Profile) {
		OutAsset.Reset();
	} else {
		OutAsset = bLibraryCopy ? Profile->SourceAsset : FSoftObjectPath(Profile);
	}
}

bool FLayoutObjectState::MatchesApplied(const FLayoutObjectState& Live, const AActor& Actor) const {
	const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor);
	if (!Spawner) {
		return Live == *this;
	}
	FGuid ResolvedId;
	FSoftObjectPath ResolvedAsset;
	GetPersonalityRef(FindPersonality(*Spawner, false), ResolvedId, ResolvedAsset);
	// The mix as ApplyTo would leave it, read back as Refresh would
	TArray<FPersonalityMixRef> ResolvedMix;
	for (const FPersonalityMixEntry& Entry : FindPersonalityMix(*Spawner, false)) {
		FPersonalityMixRef& Ref = ResolvedMix.AddDefaulted_GetRef();
		GetPersonalityRef(Entry.Profile.Get(), Ref.Id, Ref.Asset);
		Ref.Weight = Entry.Weight;
	}
	return Live.SameExceptPersonality(*this) && Live.Personality == ResolvedId && Live.PersonalityAsset == ResolvedAsset
		&& Live.PersonalityMix == ResolvedMix;
}

void FLayoutObjectState::ApplySpawnerSettings(ASpawnerWaypoint& Spawner) const {
	Spawner.batchCount = BatchCount;
	Spawner.spawnDelay = SpawnDelay;
	Spawner.spawnLength = SpawnLength;
	Spawner.spawnWidth = SpawnWidth;
	Spawner.personality = FindPersonality(Spawner);
	Spawner.personalityMix = FindPersonalityMix(Spawner);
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
	Ar << Transform << WaypointName;
	ReplayArchive::SerializeArray(Ar, WaypointSets, sizeof(int32));
	Ar << PlaneSize << BatchCount << SpawnDelay << SpawnLength << SpawnWidth;
	if (FileVersion >= 5) {
		FString AssetPath = PersonalityAsset.ToString();
		Ar << Personality << AssetPath;
		if (Ar.IsLoading()) {
			PersonalityAsset = FSoftObjectPath(AssetPath);
		}
	} else {
		// Before ids: the asset's path, where the id is now
		FString PersonalityPath = PersonalityAsset.ToString();
		Ar << PersonalityPath;
		if (Ar.IsLoading()) {
			Personality.Invalidate();
			PersonalityAsset = FSoftObjectPath(PersonalityPath);
		}
	}

	TArray<FControllerEntryPaths> StepPaths;
	if (Ar.IsSaving()) {
		for (const FControllerEntry& Step : Steps) {
			StepPaths.Add(FControllerEntryPaths::FromEntry(Step));
		}
	}
	ReplayArchive::SerializeSteps(Ar, StepPaths);
	if (Ar.IsLoading() && !Ar.IsError()) {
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
	// Format 6: made by the floorplan importer (older files: hand-placed)
	if (FileVersion >= 6) {
		Ar << bFromFloorplan;
	}
	// Format 7: lifts' floors, spacing and speed (older files keep the defaults)
	if (FileVersion >= 7) {
		Ar << LiftStops << LiftSpacing << LiftSpeed;
	}
	// Format 8: which of a lift's floors open at the back
	if (FileVersion >= 8) {
		Ar << LiftRearDoors;
	}
	// Format 9: a spawner's mixed personalities, as Personality is (older files: not mixed)
	if (FileVersion >= 9) {
		ReplayArchive::SerializeArray(Ar, PersonalityMix, sizeof(FGuid) + sizeof(int32) + sizeof(float), [](FArchive& EntryAr, FPersonalityMixRef& Entry) {
			FString Path = Entry.Asset.ToString();
			EntryAr << Entry.Id << Path << Entry.Weight;
			if (EntryAr.IsLoading()) Entry.Asset = FSoftObjectPath(Path);
		});
	}
}

bool FLayoutObjectState::operator==(const FLayoutObjectState& Other) const {
	return SameExceptPersonality(Other) && Personality == Other.Personality && PersonalityAsset == Other.PersonalityAsset
		&& PersonalityMix == Other.PersonalityMix;
}

bool FLayoutObjectState::SameExceptPersonality(const FLayoutObjectState& Other) const {
	// The same fields as Refresh
	return AreSameTransforms(Transform, Other.Transform) && WaypointName.Equals(Other.WaypointName, ESearchCase::CaseSensitive)
		&& WaypointSets == Other.WaypointSets && ArrivalArea == Other.ArrivalArea && ArrivalTolerance == Other.ArrivalTolerance
		&& PlaneSize == Other.PlaneSize && BatchCount == Other.BatchCount && SpawnDelay == Other.SpawnDelay
		&& SpawnLength == Other.SpawnLength && SpawnWidth == Other.SpawnWidth
		&& AreSameSteps(Steps, Other.Steps) && LaneFlow == Other.LaneFlow && bFlowMandatory == Other.bFlowMandatory
		&& LaneCount == Other.LaneCount && BeltSpeed == Other.BeltSpeed && MaxHoldSeconds == Other.MaxHoldSeconds
		&& MaxAgentsInside == Other.MaxAgentsInside && bEscalatorDown == Other.bEscalatorDown
		&& LiftStops == Other.LiftStops && LiftSpacing == Other.LiftSpacing && LiftSpeed == Other.LiftSpeed && LiftRearDoors == Other.LiftRearDoors
		&& DensityAreaType == Other.DensityAreaType && bFromFloorplan == Other.bFromFloorplan;
}
