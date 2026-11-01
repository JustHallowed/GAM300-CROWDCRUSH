#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "MainMenuGameMode.generated.h"

class UUserWidget;

// Shows the game mode's menu widget with a mouse cursor and UI-only input.
UCLASS()
class LAYOUTEDITOR_API AMainMenuPlayerController : public APlayerController {
	GENERATED_BODY()

public:
	AMainMenuPlayerController();

protected:
	virtual void BeginPlay() override;

	// Gives the game its input back when the menu's level is left (see the .cpp).
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};


 // Game mode of the MainMenu level: no camera pawn or editor tools, just the menu. The level uses BP_MainMenuGameMode,
 // a Blueprint of this class, as its GameMode Override, so the menu widget can be picked in the editor.
UCLASS()
class LAYOUTEDITOR_API AMainMenuGameMode : public AGameModeBase {
	GENERATED_BODY()

public:
	AMainMenuGameMode();

	// Widget shown as the menu: WBP_MainMenu, a Widget Blueprint made from UMainMenuWidget (set in BP_MainMenuGameMode).
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Menu")
	TSubclassOf<UUserWidget> MenuWidgetClass;
};
