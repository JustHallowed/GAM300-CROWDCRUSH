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
class UWidget;
class UWidgetSwitcher;

/**
 * The start menu: Home (recent projects), New Project, My Projects and Getting Started pages.
 * All behaviour is here in C++ (it calls UProjectSystem); the look is designed in WBP_MainMenu, a Widget Blueprint made
 * from this class. Its widgets named like the properties below (HomeButton, RecentProjectsBox, ...) are picked up
 * automatically. Most that are missing are simply not used; the project folder ones (ChangeLocationButton,
 * OpenProjectButton, OpenProjectMessage) are made in code when missing, so those features work before the Designer has them.
 */
UCLASS()
class LAYOUTEDITOR_API UMainMenuWidget : public UUserWidget {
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
	/** Home's slogan and the line under it. Text set in code (the Designer's is placeholder); bound as UWidget and only
	 *  written when they are text blocks, as their type in WBP_MainMenu can't be checked from code. */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> SloganText;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> ExplanationText;
	/** Home's Past Simulation Reports block, hidden until reports are listed there */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> ReportsBorder;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> ReportsTitle;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> ReportsSubtitle;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> ReportsEmptyText;

	// Getting Started
	/** The page's steps. Text set in code, so they name the editor's real buttons and panels. */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> GettingStartedBody;

	// New Project
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UEditableTextBox> ProjectNameBox;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> CreateProjectButton;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> NewProjectMessage;
	/** Folder the project will be made in. When missing, NewProjectMessage says it. */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> ProjectLocationText;
	/** Picks that folder. When missing, one is put after CreateProjectButton (if that is in a vertical or horizontal box). */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> ChangeLocationButton;

	// My Projects
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UPanelWidget> AllProjectsBox;
	/** Opens a .ccproj from anywhere. When missing, one is put at the top of AllProjectsBox. */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> OpenProjectButton;
	/** Why a project couldn't be opened. When missing, one is put at the top of AllProjectsBox. */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> OpenProjectMessage;

private:
	enum class EPage : int32 { Home, NewProject, MyProjects, GettingStarted };

	void ShowPage(EPage Page);
	/** Fills the project lists with a card per project. */
	void RefreshProjects();
	void FillProjects(UPanelWidget* Box, int32 MaxCount);
	/** Adds the Station Map button to the sidebar under Getting Started, with the same label font, colour and spacing. */
	void AddStationMapButton();
	/** Writes the slogan, the explanation and the Getting Started steps, and hides what has nothing behind it yet
	 *  (Watch tutorial, the reports block). */
	void SetUpHomeAndGettingStartedText();

	/** Shows Error (may be empty) on the New Project page, with the folder the project will be made in. */
	void ShowNewProjectMessage(const FString& Error);
	/** Shows why a project couldn't be opened (from a card or Open project), on My Projects. */
	void ShowOpenProjectMessage(const FString& Error);
	/** A card's project didn't open: the cards are made again (it may be Not found now) and the error shown. */
	void HandleCardOpenFailed(const FString& Error);

	/**
	 * OpenProjectButton / OpenProjectMessage were made in code (not in the Designer), so FillProjects puts them back
	 * at the top of AllProjectsBox each time it clears it. Each can be in the Designer on its own.
	 */
	bool bOpenProjectButtonMadeInCode = false;
	bool bOpenProjectMessageMadeInCode = false;

	UFUNCTION() void HandleHomeClicked();
	UFUNCTION() void HandleNewProjectClicked();
	UFUNCTION() void HandleMyProjectsClicked();
	UFUNCTION() void HandleGettingStartedClicked();
	UFUNCTION() void HandleStationMapClicked();
	UFUNCTION() void HandleCreateProjectClicked();
	UFUNCTION() void HandleChangeLocationClicked();
	UFUNCTION() void HandleOpenProjectClicked();
};
