#include "CrowdSimulationSubsystem.h"
#include "Components/InputComponent.h"
#include "CrowdAgentDiagnostics.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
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
	// Paused nothing is simulated, so the frame cap would only cut the camera's time; running it's back from the first frame
	ApplyDilation(GetEffectiveSpeed());
}

bool UCrowdSimulationSubsystem::IsPaused() const {
	return GetWorld()->IsPaused();
}

void UCrowdSimulationSubsystem::KeepPlayerToolsRunning() {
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
	if (Pawn && Pawn->InputComponent) {
		SetExecuteWhenPaused(*Pawn->InputComponent);
	}
	ForEachPlayerTool(*GetWorld(), [](AActor& Actor) { SetTickableWhenPaused(Actor); });
	// Tools spawned since the speed was set
	KeepPlayerToolsAtRealTime(true);
}

TStatId UCrowdSimulationSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdSimulationSubsystem, STATGROUP_Tickables);
}

void UCrowdSimulationSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
	// DeltaTime is dilated already: the real frame time decides how far the next frame may go
	LimitSpeedFor(FApp::GetDeltaTime());
}

void UCrowdSimulationSubsystem::SetSpeed(float NewSpeed) {
	Speed = FMath::Clamp(NewSpeed, MinSpeed, MaxSpeed);
	ApplyDilation(Speed);
	KeepPlayerToolsAtRealTime(true);
}

float UCrowdSimulationSubsystem::GetEffectiveSpeed() const {
	const AWorldSettings* WorldSettings{ GetWorld()->GetWorldSettings() };
	return WorldSettings ? WorldSettings->TimeDilation : 1.f;
}

void UCrowdSimulationSubsystem::LimitSpeedFor(float RealDeltaSeconds) {
	if (Speed <= 1.f) return;	// Real time or slower: frames are no longer than the level allows anyway

	// The next frame is about as long as this one. Not below real time: a very slow game stays as it would be unsped.
	const float Dilation{ FMath::Clamp(MaxSimStep / FMath::Max(RealDeltaSeconds, UE_KINDA_SMALL_NUMBER), 1.f, Speed) };
	if (Dilation != GetEffectiveSpeed()) {
		ApplyDilation(Dilation);
		KeepPlayerToolsAtRealTime(false);
	}
}

void UCrowdSimulationSubsystem::ApplyDilation(float Dilation) {
	AWorldSettings* WorldSettings{ GetWorld()->GetWorldSettings() };
	if (!WorldSettings) return;
	if (!LevelMaxFrameTime) {
		LevelMaxFrameTime = WorldSettings->MaxUndilatedFrameTime;
	}
	WorldSettings->SetTimeDilation(Dilation);
	// The engine clamps a frame to MaxUndilatedFrameTime × dilation, the camera's too: sped up and running, a hitch frame
	// mustn't simulate much more than MaxSimStep either. HitchHeadroom leaves frames a little longer than the last one
	// (which set Dilation) whole. Paused, or real time and slower, keep the level's own limit.
	const bool bCapFrames{ Dilation > 1.f && !IsPaused() };
	WorldSettings->MaxUndilatedFrameTime = bCapFrames
		? FMath::Max(FMath::Min(*LevelMaxFrameTime, HitchHeadroom * MaxSimStep / Dilation), WorldSettings->MinUndilatedFrameTime)
		: *LevelMaxFrameTime;
}

void UCrowdSimulationSubsystem::KeepPlayerToolsAtRealTime(bool bFindTools) {
	const APlayerController* Controller{ GetWorld()->GetFirstPlayerController() };
	APawn* Pawn{ Controller ? Controller->GetPawn() : nullptr };
	// Looking for them walks every actor: only when asked, or for a new pawn
	if (bFindTools || Pawn != PlayerToolsPawn.Get()) {
		PlayerToolsPawn = Pawn;
		PlayerTools.Reset();
		ForEachPlayerTool(*GetWorld(), [this](AActor& Actor) { PlayerTools.Add(&Actor); });
	}
	// The effective dilation (cinematic dilation included) is what their ticks are scaled by
	const AWorldSettings* WorldSettings{ GetWorld()->GetWorldSettings() };
	const float RealTime{ WorldSettings ? 1.f / WorldSettings->GetEffectiveTimeDilation() : 1.f };
	for (const TWeakObjectPtr<AActor>& Tool : PlayerTools) {
		if (AActor* Actor{ Tool.Get() }) {
			Actor->CustomTimeDilation = RealTime;
		}
	}
}

void UCrowdSimulationSubsystem::ForEachPlayerTool(const UWorld& World, TFunctionRef<void(AActor&)> Visit) {
	const APlayerController* Controller{ World.GetFirstPlayerController() };
	APawn* Pawn{ Controller ? Controller->GetPawn() : nullptr };
	if (!Pawn) return;

	Visit(*Pawn);
	// The transform gizmo is spawned by the pawn with the pawn as its owner
	for (TActorIterator<AActor> It(&World); It; ++It) {
		if (It->GetOwner() == Pawn) {
			Visit(**It);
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
	//Count stuck agents of the new run only
	if (UCrowdAgentDiagnostics* Diagnostics = GetWorld()->GetSubsystem<UCrowdAgentDiagnostics>()) {
		Diagnostics->ResetStuckTally();
	}
	//If current simulation is pause, run one frame to make the old agents to be removed, then pause the simulation again
	if (IsPaused()) {
		SetPaused(false);	//Run one frame to remove the old agents
		//Set a timer to pause the simulation again, so the simulation is paused after this function is called which is next frame
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UCrowdSimulationSubsystem::SetPaused, true));
	}
}