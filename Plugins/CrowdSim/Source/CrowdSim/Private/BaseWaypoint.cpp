#include "BaseWaypoint.h"
#include "WaypointHandlerSubsystem.h"
#include "Components/PrimitiveComponent.h"

// Sets default values
ABaseWaypoint::ABaseWaypoint()
{
	// Ticks to notice when it has stopped moving (GetSettledLocation)
	PrimaryActorTick.bCanEverTick = true;

}

UClass* ABaseWaypoint::GetRegisteredClass() const {
	UClass* Class = GetClass();
	while (Class && !Class->HasAnyClassFlags(CLASS_Native)) {
		Class = Class->GetSuperClass();
	}
	return Class;
}

void ABaseWaypoint::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	StopMeshesAffectingNavigation();
}

void ABaseWaypoint::StopMeshesAffectingNavigation()
{
	TInlineComponentArray<UPrimitiveComponent*> primitives(this);
	for (UPrimitiveComponent* primitive : primitives) {
		primitive->SetCanEverAffectNavigation(false);
	}
}

// Called when the game starts or when spawned
void ABaseWaypoint::BeginPlay()
{
	Super::BeginPlay();
	StopMeshesAffectingNavigation();
	settledLocation = lastLocation = GetActorLocation();
	settledYaw = lastYaw = GetActorRotation().Yaw;
	registeredName = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>()->RegisterWaypoint(GetRegisteredClass(), this, WaypointName);
	// Sets typed in the Details panel of a level-placed waypoint haven't been cleaned yet
	WaypointSets = CleanSetNames(WaypointSets);
	JoinSets();
}

void ABaseWaypoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	if (UWaypointHandlerSubsystem* waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() }) {
		waypoints->DeregisterWaypoint(GetRegisteredClass(), this, registeredName);
	}
	registeredName.Reset();
}

// Called every frame
void ABaseWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// Still moving or turning (e.g. being dragged): wait until it stops. Turning counts: its arrival area turns with it
	const FVector location{ GetActorLocation() };
	const double yaw{ GetActorRotation().Yaw };
	if (!location.Equals(lastLocation) || !FMath::IsNearlyEqual(yaw, lastYaw, YawTolerance)) {
		lastLocation = location;
		lastYaw = yaw;
		stillTime = 0.f;
		return;
	}

	// Stood still long enough at a new position or yaw: send the agents heading here to their spots in the area there
	stillTime += DeltaTime;
	if (stillTime >= SettleTime && (!location.Equals(settledLocation) || !FMath::IsNearlyEqual(yaw, settledYaw, YawTolerance))) {
		const FTransform fromPose{ GetSettledPose() };
		settledLocation = location;
		settledYaw = yaw;
		if (UWaypointHandlerSubsystem* waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() }) {
			waypoints->MovedWaypoint(this, fromPose);
		}
	}
}

FVector ABaseWaypoint::FollowSpot(const FVector& spot, const FTransform& fromPose) const {
	// Where it was in the area (local: X along the waypoint's forward), pulled into the area as it is now
	FVector local{ fromPose.InverseTransformPosition(spot) };
	local.X = FMath::Clamp(local.X, -despawnLength * 50., despawnLength * 50.);
	local.Y = FMath::Clamp(local.Y, -despawnWidth * 50., despawnWidth * 50.);
	return GetSettledPose().TransformPosition(local);
}

bool ABaseWaypoint::SetWaypointName(const FString& name) {
	const FString trimmed{ name.TrimStartAndEnd() };
	if (!IsWaypointRegistered()) {	// BeginPlay registers it under WaypointName (an empty one gets <Class>_<n>)
		WaypointName = trimmed;
		return true;
	}
	if (trimmed.IsEmpty()) return false;
	UWaypointHandlerSubsystem* waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() };
	if (!waypoints || !waypoints->RenameWaypoint(GetRegisteredClass(), this, trimmed)) return false;
	registeredName = trimmed;
	WaypointName = trimmed;
	return true;
}

void ABaseWaypoint::SetWaypointSets(const TArray<FString>& sets) {
	LeaveSets();
	WaypointSets = CleanSetNames(sets);
	JoinSets();
}

void ABaseWaypoint::LeaveAndJoinSets(const TArray<FString>& toLeave, const TArray<FString>& toJoin) {
	const TArray<FString> leave{ CleanSetNames(toLeave) };	// Clean group name e.g. " grp1 " leaves grp1
	TArray<FString> sets{ WaypointSets };
	sets.RemoveAll([&leave](const FString& set) { 	
		return leave.Contains(set); 
	});
	sets.Append(toJoin);
	SetWaypointSets(sets);	// Drops sets it was already in from toJoin, so none is in the list twice
}

TArray<FString> ABaseWaypoint::CleanSetNames(const TArray<FString>& sets) {
	TArray<FString> cleaned;
	for (const FString& set : sets) {
		FString name{ set.TrimStartAndEnd() };
		if (!name.IsEmpty()) {
			cleaned.AddUnique(MoveTemp(name));
		}
	}
	return cleaned;
}

TArray<FString> ABaseWaypoint::FindSharedSets(TConstArrayView<ABaseWaypoint*> waypoints)
{
	if (waypoints.IsEmpty()) return {};
	TArray<FString> shared{ waypoints[0]->WaypointSets };
	for (const ABaseWaypoint* waypoint : waypoints) {
		shared.RemoveAll([waypoint](const FString& set) { return !waypoint->WaypointSets.Contains(set); });	// Keep only sets this one is in too
	}
	return shared;
}

void ABaseWaypoint::SetSharedSets(TConstArrayView<ABaseWaypoint*> waypoints, const TArray<FString>& sets)
{
	const TArray<FString> cleaned{ CleanSetNames(sets) };
	// Shared sets no longer in the list: every waypoint leaves them
	const TArray<FString> removed{ FindSharedSets(waypoints).FilterByPredicate([&cleaned](const FString& set) { return !cleaned.Contains(set); }) };
	for (ABaseWaypoint* waypoint : waypoints) {
		waypoint->LeaveAndJoinSets(removed, cleaned);
	}
}

void ABaseWaypoint::JoinSets() {
	if (!IsWaypointRegistered()) return;	// Not on the subsystem's list yet: BeginPlay joins them
	UWaypointHandlerSubsystem* waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() };	//Get the waypoint subsystem that holds all waypoints names and groups
	if (!waypoints) return;	// No subsystem, return
	for (const FString& set : WaypointSets) {	//loop through the list of group names
		// Add this waypoint to each of its groups.
		waypoints->AddWaypointToSet(GetRegisteredClass(), set, registeredName);	//GetRegisteredClass: Get type of this waypoint, set: name of the group, registeredName: name of this waypoint
	}
}

void ABaseWaypoint::LeaveSets() {
	if (!IsWaypointRegistered()) return;	// Not on the subsystem's list: it isn't in any set there
	UWaypointHandlerSubsystem* waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() };
	if (!waypoints) return;	// No subsystem, return
	for (const FString& set : WaypointSets) {
		// Remove this waypoint from each of its groups
		waypoints->RemoveWaypointFromSet(GetRegisteredClass(), set, registeredName);	//GetRegisteredClass: Get type of this waypoint, set: name of the group, registeredName: name of this waypoint
	}
}
