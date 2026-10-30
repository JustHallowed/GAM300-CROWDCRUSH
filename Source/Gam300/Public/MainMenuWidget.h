#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateTypes.h"
#include "MainMenuWidget.generated.h"

class UButton;
class UEditableTextBox;
class UPanelWidget;
class UProjectCardWidget;
class UTextBlock;
class UWidgetSwitcher;

/**
 * The start menu: Home (recent projects), New Project, My Projects and Getting Started pages.
 * All behaviour is here in C++ (it calls UProjectSystem); the look is designed in WBP_MainMenu, a Widget Blueprint made
 * from this class. Its widgets named like the properties below (HomeButton, RecentProjectsBox, ...) are picked up
 * automatically, and any that are missing are simply not used.
 */
UCLASS()
class GAM300_API UMainMenuWidget : public UUserWidget {
	GENERATED_BODY()

public:
	UMainMenuWidget(const FObjectInitializer& ObjectInitializer);

	/** Look of the sidebar buttons (Home, New Project, ...). Applied by this class, so they needn't be styled in the Designer. */
	UPROPERTY(EditAnywhere, Category = "Menu|Sidebar")
	FButtonStyle SidebarButtonStyle;

	/** Look of the sidebar button of the page being shown */
	UPROPERTY(EditAnywhere, Category = "Menu|Sidebar")
	FButtonStyle SidebarSelectedStyle;

	/** Card shown for each project. Set it to a Widget Blueprint made from UProjectCardWidget to design the cards. */
	UPROPERTY(EditAnywhere, Category = "Menu")
	TSubclassOf<UProjectCardWidget> ProjectCardClass;

protected:
	virtual void NativeOnInitialized() override;

	// Sidebar
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> HomeButton;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> NewProjectButton;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> MyProjectsButton;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> GettingStartedButton;
	/** Opens the station map (UStationMapSettings::MapLevel) instead of showing a page. Made by AddStationMapButton when the Designer has none. */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> StationMapButton;

	/** Pages in this order: Home, New Project, My Projects, Getting Started */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidgetSwitcher> PageSwitcher;

	// Home
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> StartNewProjectButton;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> WatchTutorialButton;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UPanelWidget> RecentProjectsBox;

	// New Project
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UEditableTextBox> ProjectNameBox;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> CreateProjectButton;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> NewProjectMessage;

	// My Projects
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UPanelWidget> AllProjectsBox;

private:
	enum class EPage : int32 { Home, NewProject, MyProjects, GettingStarted };

	void ShowPage(EPage Page);
	/** Fills the project lists with a card per project. */
	void RefreshProjects();
	void FillProjects(UPanelWidget* Box, int32 MaxCount);
	/** Adds the Station Map button to the sidebar under Getting Started, with the same label font, colour and spacing. */
	void AddStationMapButton();

	UFUNCTION() void HandleHomeClicked();
	UFUNCTION() void HandleNewProjectClicked();
	UFUNCTION() void HandleMyProjectsClicked();
	UFUNCTION() void HandleGettingStartedClicked();
	UFUNCTION() void HandleStationMapClicked();
	UFUNCTION() void HandleCreateProjectClicked();
};
