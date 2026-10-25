#include "MainMenuGameMode.h"
#include "Blueprint/UserWidget.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/InputSettings.h"

AMainMenuPlayerController::AMainMenuPlayerController() {
	bShowMouseCursor = true;	// Show the mouse cursor in the menu
}

void AMainMenuPlayerController::BeginPlay() {
	Super::BeginPlay();

	const AMainMenuGameMode* GameMode = GetWorld()->GetAuthGameMode<AMainMenuGameMode>();	//Set to main menu mode
	if (!IsLocalController() || !GameMode || !GameMode->MenuWidgetClass) return;

	//Create menu from WBP_MainMenu (which is set in BP_MainMenuGameMode) and show to screen
	UUserWidget* Menu = CreateWidget<UUserWidget>(this, GameMode->MenuWidgetClass);	// Create the menu widget
	Menu->SetIsFocusable(true); // So it can take keyboard focus (typing the project name)
	Menu->AddToViewport();		// Add the menu to the viewport so it is visible

	//When the menu is open, the game should not receive input. The menu should receive all input, including mouse and keyboard.
	FInputModeUIOnly InputMode;
	InputMode.SetWidgetToFocus(Menu->TakeWidget());	//Typing goes straight to menu
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);	// Don't lock the mouse to the viewport, so it can leave the window if the user alt-tabs or clicks outside the window
	SetInputMode(InputMode);
}

void AMainMenuPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason) {
	// UI-only input makes the game viewport ignore game input, and the viewport outlives the level. Without this the
	// station level opened from the menu got no keyboard or mouse input (no WASD, camera or gizmo).
	// Put the viewport back to the project's defaults, as if the menu had never been shown.
	if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr) {
		const UInputSettings* InputSettings = GetDefault<UInputSettings>();
		Viewport->SetIgnoreInput(false);	// Allow the game to receive input again
		Viewport->SetMouseCaptureMode(InputSettings->DefaultViewportMouseCaptureMode);	// Restore the default mouse capture mode
		Viewport->SetMouseLockMode(InputSettings->DefaultViewportMouseLockMode);	// Restore the default mouse lock mode
	}
	Super::EndPlay(EndPlayReason);
}

AMainMenuGameMode::AMainMenuGameMode() {
	PlayerControllerClass = AMainMenuPlayerController::StaticClass();
	DefaultPawnClass = nullptr; // Nothing to fly around in the menu
}
