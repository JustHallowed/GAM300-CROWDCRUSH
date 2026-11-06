#include "CrowdSimulationSubsystem.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "SpawnerWaypoint.h"
#include "TimerManager.h"
#include "WaypointHandlerSubsystem.h"

namespace {
	void SetTickableWhenPaused(AActor& Actor) {
		Actor.SetTickableWhenPaused(true);
		Actor.ForEachComponent<UActorComponent>(false, [](UActorComponent* Component) {
			Component->SetTickableWhenPaused(true);
		});
	}

	/** Input events bound in Blueprint (key, axis, action) only fire while paused if they are marked to. */
	void SetExecuteWhenPaused(UInputComponent& Input) {
		for (FInputKeyBinding& Binding : Input.KeyBindings) Binding.bExecuteWhenPaused = true;
		for (FInputAxisBinding& Binding : Input.AxisBindings) Binding.bExecuteWhenPaused = true;
		for (FInputAxisKeyBinding& Binding : Input.AxisKeyBindings) Binding.bExecuteWhenPaused = true;
		for (int32 i{}; i < Input.GetNumActionBindings(); ++i) Input.GetActionBinding(i).bExecuteWhenPaused = true;
	}
}

void UCrowdSimulationSubsystem::SetPaused(bool bPaused) {
	if (bPaused) {
		KeepPlayerToolsRunning();
	}
	UGameplayStatics::SetGamePaused(GetWorld(), bPaused);
}

bool UCrowdSimulationSubsystem::IsPaused() const {
	return GetWorld()->IsPaused();
}

void UCrowdSimulationSubsystem::KeepPlayerToolsRunning() const {
	APlayerController* Controller{ GetWorld()->GetFirstPlayerController() };
	if (!Controller) return;

	// Without a full tick a paused controller drops mouse-look rotation and doesn't update the camera view.
	// The flag is protected in C++ but BlueprintReadWrite, so it's set through reflection like a Blueprint would.
	if (const FBoolProperty* FullTickProperty{ FindFProperty<FBoolProperty>(APlayerController::StaticClass(), TEXT("bShouldPerformFullTickWhenPaused")) }) {
		FullTickProperty->SetPropertyValue_InContainer(Controller, true);
	}
	else {
		UE_LOG(LogTemp, Warning, TEXT("CrowdSimulationSubsystem: bShouldPerformFullTickWhenPaused not found, the camera won't move while paused"));
	}

	APawn* Pawn{ Controller->GetPawn() };
	if (!Pawn) return;

	SetTickableWhenPaused(*Pawn);
	if (Pawn->InputComponent) {
		SetExecuteWhenPaused(*Pawn->InputComponent);
	}

	// The transform gizmo is spawned by the pawn with the pawn as its owner
	for (TActorIterator<AActor> It(GetWorld()); It; ++It) {
		if (It->GetOwner() == Pawn) {
			SetTickableWhenPaused(**It);
		}
	}
}

bool UCrowdSimulationSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCrowdSimulationSubsystem::Restart() {
	//Restart all spwaners in the level
	for (TActorIterator<ASpawnerWaypoint> It(GetWorld()); It; ++It) {
		It->RestartSpawning();
	}
	//Deleted agents yet to reached their waypoint destinations, so have to remove them 
	//If dont call need to wait rill the next time navmesh rebuilds to remove them, which is not ideal 
	UWaypointHandlerSubsystem* Waypoints = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() ;
	if (Waypoints) {
		Waypoints->ForgetDestroyedAgents();
	}
	//If current simulation is pause, run one frame to make the old agents to be removed, then pause the simulation again
	if (IsPaused()) {
		SetPaused(false);	//Run one frame to remove the old agents
		//Set a timer to pause the simulation again, so the simulation is paused after this function is called which is next frame
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UCrowdSimulationSubsystem::SetPaused, true));
	}
}