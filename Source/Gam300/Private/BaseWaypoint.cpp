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
	registeredName = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>()->RegisterWaypoint(GetRegisteredClass(), this, WaypointName);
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

	// Still moving (e.g. being dragged): wait until it stops
	const FVector location{ GetActorLocation() };
	if (!location.Equals(lastLocation)) {
		lastLocation = location;
		stillTime = 0.f;
		return;
	}

	// Stood still long enough at a new position: send the agents heading here to it
	stillTime += DeltaTime;
	if (stillTime >= SettleTime && !location.Equals(settledLocation)) {
		settledLocation = location;
		if (UWaypointHandlerSubsystem* waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() }) {
			waypoints->MovedWaypoint(this);
		}
	}
}
