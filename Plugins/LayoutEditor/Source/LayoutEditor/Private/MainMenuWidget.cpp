#include "MainMenuWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "FileDialogs.h"
#include "Kismet/GameplayStatics.h"
#include "MenuWidgets.h"
#include "ProjectCardWidget.h"
#include "ProjectSystem.h"
#include "StationMapSettings.h"
#include "Styling/CoreStyle.h"

namespace {
	// Copies a vertical or horizontal box slot's spacing to another slot of the same type (Station Map button)
	template <typename TBoxSlot>
	void CopyStationMapBoxSlot(const UPanelSlot* From, UPanelSlot* To) {
		const TBoxSlot* Template = Cast<TBoxSlot>(From);
		TBoxSlot* BoxSlot = Cast<TBoxSlot>(To);
		if (!Template || !BoxSlot) return;
		BoxSlot->SetPadding(Template->GetPadding());
		BoxSlot->SetSize(Template->GetSize());
		BoxSlot->SetHorizontalAlignment(Template->GetHorizontalAlignment());
		BoxSlot->SetVerticalAlignment(Template->GetVerticalAlignment());
	}
}

UMainMenuWidget::UMainMenuWidget(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer) {
	// The figma mockup's look
	const FLinearColor Blue = FLinearColor::FromSRGBColor(FColor(0x4F, 0xA3, 0xE0));	//Set to the Blue color used in figma
	SidebarButtonStyle = MenuWidgets::RoundedButtonStyle(FLinearColor::Transparent, FLinearColor(1.f, 1.f, 1.f, 0.08f));	//Unselected tabs are transparent (invisible box), faint white on hover
	SidebarSelectedStyle = MenuWidgets::RoundedButtonStyle(Blue, Blue * 1.15f);	//Selected tab is filled blue, a bit lighter on hover
}

//Only run once when menu is created, it connect buttons and fills the projects
void UMainMenuWidget::NativeOnInitialized() {
	Super::NativeOnInitialized();

	// WBP_MainMenu has no Station Map button in its Designer, so it's made here
	if (!StationMapButton) AddStationMapButton();

	//Connect each button to what it does
	if (HomeButton) HomeButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleHomeClicked);
	if (NewProjectButton) NewProjectButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleNewProjectClicked);
	if (MyProjectsButton) MyProjectsButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleMyProjectsClicked);
	if (GettingStartedButton) GettingStartedButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleGettingStartedClicked);
	if (StationMapButton) {
		StationMapButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleStationMapClicked);
		StationMapButton->SetStyle(SidebarButtonStyle);	// Never the selected tab: it leaves the menu
	}
	if (StartNewProjectButton) StartNewProjectButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleNewProjectClicked);
	// No tutorial video yet: hidden by SetUpHomeAndGettingStartedText, still wired to Getting Started for when it's shown
	if (WatchTutorialButton) WatchTutorialButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleGettingStartedClicked);
	SetUpHomeAndGettingStartedText();
	if (CreateProjectButton) CreateProjectButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleCreateProjectClicked);

	//Project folder controls the Designer doesn't have yet are made here. Remove this once WBP_MainMenu has them.
	//They're action buttons in the selected tab's filled blue look.
	const FButtonStyle& ActionButtonStyle = SidebarSelectedStyle;
	if (!ChangeLocationButton) {
		UButton* Button = MenuWidgets::MakeTextButton(*WidgetTree, TEXT("Change location..."), ActionButtonStyle);
		if (MenuWidgets::InsertAfter(CreateProjectButton, Button)) {
			ChangeLocationButton = Button;
		}
	}
	if (!OpenProjectButton) {
		OpenProjectButton = MenuWidgets::MakeTextButton(*WidgetTree, TEXT("Open project file..."), ActionButtonStyle);
		bOpenProjectButtonMadeInCode = true;
	}
	if (!OpenProjectMessage) {
		OpenProjectMessage = WidgetTree->ConstructWidget<UTextBlock>();
		OpenProjectMessage->SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 12));
		OpenProjectMessage->SetAutoWrapText(true);
		bOpenProjectMessageMadeInCode = true;
	}
	if (ChangeLocationButton) ChangeLocationButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleChangeLocationClicked);
	OpenProjectButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleOpenProjectClicked);

	//Show project cards, and start on home page
	RefreshProjects();
	ShowPage(EPage::Home);
}

void UMainMenuWidget::ShowPage(EPage Page) {
	if (PageSwitcher) {
		PageSwitcher->SetActiveWidgetIndex(static_cast<int32>(Page));
	}

	// Highlight the sidebar button of the page being shown
	const TPair<UButton*, EPage> Items[] = {
		{ HomeButton, EPage::Home }, { NewProjectButton, EPage::NewProject },
		{ MyProjectsButton, EPage::MyProjects }, { GettingStartedButton, EPage::GettingStarted } };
	for (const TPair<UButton*, EPage>& Item : Items) {
		if (Item.Key) {
			Item.Key->SetStyle(Item.Value == Page ? SidebarSelectedStyle : SidebarButtonStyle);
		}
	}

	if (Page == EPage::NewProject && ProjectNameBox) {
		if (const UProjectSystem* Projects = UProjectSystem::Get(this)) {
			ProjectNameBox->SetText(FText::FromString(Projects->MakeUniqueProjectName()));
		}
		ShowNewProjectMessage(FString());
	}
	if (Page == EPage::MyProjects) {
		ShowOpenProjectMessage(FString());
	}
}

void UMainMenuWidget::ShowNewProjectMessage(const FString& Error) {
	const UProjectSystem* Projects = UProjectSystem::Get(this);
	const FString Location = Projects ? FString::Printf(TEXT("Location: %s"), *Projects->GetNewProjectLocation()) : FString();
	if (ProjectLocationText) {
		ProjectLocationText->SetText(FText::FromString(Location));
		if (NewProjectMessage) {
			NewProjectMessage->SetText(FText::FromString(Error));
		}
	} else if (NewProjectMessage) {
		NewProjectMessage->SetText(FText::FromString(Error.IsEmpty() ? Location : Error + TEXT("\n") + Location));
	}
}

void UMainMenuWidget::ShowOpenProjectMessage(const FString& Error) {
	// A card on Home has no message area there, so its error is shown on My Projects.
	// ShowPage clears the message, so the error is set after it.
	if (!Error.IsEmpty() && PageSwitcher && PageSwitcher->GetActiveWidgetIndex() != static_cast<int32>(EPage::MyProjects)) {
		ShowPage(EPage::MyProjects);
	}
	if (OpenProjectMessage) {
		OpenProjectMessage->SetText(FText::FromString(Error));
		OpenProjectMessage->SetVisibility(Error.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
}

void UMainMenuWidget::HandleCardOpenFailed(const FString& Error) {
	// The project may have been moved or deleted since the cards were made: show it as Not found now
	RefreshProjects();
	ShowOpenProjectMessage(Error);
}

void UMainMenuWidget::RefreshProjects() {
	FillProjects(RecentProjectsBox, 3);
	FillProjects(AllProjectsBox, MAX_int32);
}

//Fill the project box with project cards (most recently open first)
void UMainMenuWidget::FillProjects(UPanelWidget* Box, int32 MaxCount) {
	const UProjectSystem* Projects = UProjectSystem::Get(this);
	if (!Box || !Projects || !ProjectCardClass) return;	// ProjectCardClass is WBP_ProjectCard, set in WBP_MainMenu

	Box->ClearChildren();	//Remove old cards
	if (Box == AllProjectsBox) {
		if (bOpenProjectButtonMadeInCode) Box->AddChild(OpenProjectButton);
		if (bOpenProjectMessageMadeInCode) Box->AddChild(OpenProjectMessage);
	}

	const TArray<FProjectInfo> List = Projects->GetRecentProjects(MaxCount);
	for (const FProjectInfo& Project : List) {
		//Copy of WBP_ProjectCard showing the project
		UProjectCardWidget* Card = CreateWidget<UProjectCardWidget>(this, ProjectCardClass);
		Card->SetProject(Project);
		Card->OnOpenFailed.BindUObject(this, &UMainMenuWidget::HandleCardOpenFailed);
		Card->OnRemoved.BindUObject(this, &UMainMenuWidget::RefreshProjects);
		Box->AddChild(Card);
	}
	//If no project yet, show message instead of leaving it empty
	if (List.IsEmpty()) {
		UTextBlock* Message = WidgetTree->ConstructWidget<UTextBlock>();
		Message->SetText(FText::FromString(TEXT("No projects yet. Start a new one.")));
		Message->SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 12));
		Box->AddChild(Message);
	}
}

void UMainMenuWidget::HandleHomeClicked() { ShowPage(EPage::Home); }
void UMainMenuWidget::HandleNewProjectClicked() { ShowPage(EPage::NewProject); }
void UMainMenuWidget::HandleMyProjectsClicked() { ShowPage(EPage::MyProjects); }
void UMainMenuWidget::HandleGettingStartedClicked() { ShowPage(EPage::GettingStarted); }

void UMainMenuWidget::AddStationMapButton() {
	if (!GettingStartedButton) return;

	// The widget that sits in the sidebar column: Getting Started itself, or a box it is wrapped in
	UWidget* Anchor = GettingStartedButton;
	while (Anchor->GetParent() && !Anchor->GetParent()->CanHaveMultipleChildren()) {
		Anchor = Anchor->GetParent();
	}
	UPanelWidget* Column = Anchor->GetParent();
	if (!Column) return;

	UButton* Button = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("StationMapButton"));
	UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("StationMapText"));
	Label->SetText(FText::FromString(TEXT("Station Map")));
	UButtonSlot* LabelSlot = Cast<UButtonSlot>(Button->AddChild(Label));

	// Same label look as Getting Started
	if (const UTextBlock* Template = Cast<UTextBlock>(GettingStartedButton->GetContent())) {
		Label->SetFont(Template->GetFont());
		Label->SetColorAndOpacity(Template->GetColorAndOpacity());
	}
	if (const UButtonSlot* Template = Cast<UButtonSlot>(GettingStartedButton->GetContentSlot())) {
		if (LabelSlot) {
			LabelSlot->SetPadding(Template->GetPadding());
			LabelSlot->SetHorizontalAlignment(Template->GetHorizontalAlignment());
			LabelSlot->SetVerticalAlignment(Template->GetVerticalAlignment());
		}
	}

	// Right under Getting Started, spaced like it (the sidebar is a vertical or horizontal box)
	UPanelSlot* NewSlot = Column->InsertChildAt(Column->GetChildIndex(Anchor) + 1, Button);
	CopyStationMapBoxSlot<UVerticalBoxSlot>(Anchor->Slot, NewSlot);
	CopyStationMapBoxSlot<UHorizontalBoxSlot>(Anchor->Slot, NewSlot);

	StationMapButton = Button;
}

void UMainMenuWidget::SetUpHomeAndGettingStartedText() {
	// Only text blocks get text: the Designer's widget types aren't checked when binding to UWidget
	const auto SetText = [](UWidget* Widget, const TCHAR* Text) {
		if (UTextBlock* TextBlock = Cast<UTextBlock>(Widget)) {
			TextBlock->SetText(FText::FromString(Text));
		}
	};
	SetText(SloganText, TEXT("Design safer stations"));
	SetText(ExplanationText, TEXT("Build an MRT station layout, run a crowd through it and see where it gets congested."));
	// Keep steps 2-5 in step with the editor's Help > Getting started list (UImGuiSystem::DrawControlsWindow, ImGuiHelp.cpp)
	SetText(GettingStartedBody, TEXT(
		"1. Start a New Project, or open a station from My Projects or the Station Map tab.\n"
		"2. Lay out the floor and walls: pick blocks in the Place / Edit panel and click in the 3D view.\n"
		"3. Click Add Start Point and Add End Point, and place one of each.\n"
		"4. Select the start point and give it a Walk to step that targets the end point.\n"
		"5. Press Run Simulation under the 3D view, then watch the heatmap and open the Report.\n"
		"6. File > Save keeps your layout; File > Back to Menu comes back here.\n"
		"\n"
		"In the editor, Help > Controls lists every key and mouse control."));

	// Nothing behind these yet: no tutorial video, and past reports aren't listed on Home
	UWidget* const PlaceholderWidgets[] = { WatchTutorialButton.Get(), ReportsBorder.Get(), ReportsTitle.Get(), ReportsSubtitle.Get(), ReportsEmptyText.Get() };
	for (UWidget* Widget : PlaceholderWidgets) {
		if (Widget) {
			Widget->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}

//Open the OSM street map, where clicking a station opens its simulation
void UMainMenuWidget::HandleStationMapClicked() {
	const TSoftObjectPtr<UWorld>& MapLevel = GetDefault<UStationMapSettings>()->MapLevel;
	if (MapLevel.IsNull()) {
		UE_LOG(LogTemp, Warning, TEXT("Station Map: set Map Level in Project Settings -> Game -> Station Map"));
		return;
	}
	UGameplayStatics::OpenLevelBySoftObjectPtr(this, MapLevel);
}

void UMainMenuWidget::HandleCreateProjectClicked() {
	UProjectSystem* Projects = UProjectSystem::Get(this);
	if (!Projects || !ProjectNameBox) return;

	FString Error;
	if (!Projects->CreateProject(ProjectNameBox->GetText().ToString(), Error)) {
		ShowNewProjectMessage(Error);
	}
}

void UMainMenuWidget::HandleChangeLocationClicked() {
	UProjectSystem* Projects = UProjectSystem::Get(this);
	if (!Projects) return;

	FString Folder, Error;
	if (FileDialogs::PickFolder(GetWorld(), TEXT("Folder for new projects"), Projects->GetNewProjectLocation(), Folder, Error)) {
		Projects->SetNewProjectLocation(Folder);
	}
	ShowNewProjectMessage(Error);	//The new folder, or why the dialog failed (nothing when cancelled)
}

void UMainMenuWidget::HandleOpenProjectClicked() {
	UProjectSystem* Projects = UProjectSystem::Get(this);
	if (!Projects) return;

	FString ProjectFile, Error;
	if (FileDialogs::OpenFile(GetWorld(), TEXT("Open project"), MenuWidgets::ProjectFileFilter, Projects->GetNewProjectLocation(), ProjectFile, Error)) {
		Projects->OpenProjectFile(ProjectFile, Error);
	}
	ShowOpenProjectMessage(Error);	//Nothing when it opened or the dialog was cancelled
}
