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
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "ProjectCardWidget.h"
#include "ProjectSystem.h"
#include "StationMapSettings.h"
#include "Styling/CoreStyle.h"

namespace {
	UProjectSystem* GetProjectSystem(const UUserWidget& Widget) {
		const UGameInstance* GameInstance = Widget.GetGameInstance();
		return GameInstance ? GameInstance->GetSubsystem<UProjectSystem>() : nullptr;
	}

	// Default sidebar button look (Home, New Project, My Projects, Getting Started), a rounded box, Hover when hovered or pressed
	FSlateBrush RoundedBrush(const FLinearColor& Fill) {
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.TintColor = FSlateColor(Fill);
		Brush.OutlineSettings = FSlateBrushOutlineSettings(4.f, FSlateColor(FLinearColor::Transparent), 0.f);
		Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		return Brush;
	}

	FButtonStyle SidebarStyle(const FLinearColor& Fill, const FLinearColor& Hover) {
		FButtonStyle Style;
		Style.SetNormal(RoundedBrush(Fill));
		Style.SetHovered(RoundedBrush(Hover));
		Style.SetPressed(RoundedBrush(Hover * 0.9f));
		Style.SetNormalPadding(FMargin(16.f, 8.f));
		Style.SetPressedPadding(FMargin(16.f, 9.f, 16.f, 7.f));
		return Style;
	}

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
	SidebarButtonStyle = SidebarStyle(FLinearColor::Transparent, FLinearColor(1.f, 1.f, 1.f, 0.08f));	//Unselected tabs are transparent (invisible box), faint white on hover
	SidebarSelectedStyle = SidebarStyle(Blue, Blue * 1.15f);	//Selected tab is filled blue, a bit lighter on hover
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
	// NO TUTORIAL VIDEO YET!!
	if (WatchTutorialButton) WatchTutorialButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleGettingStartedClicked);
	if (CreateProjectButton) CreateProjectButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleCreateProjectClicked);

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
		if (const UProjectSystem* Projects = GetProjectSystem(*this)) {
			ProjectNameBox->SetText(FText::FromString(Projects->MakeUniqueProjectName()));
		}
		if (NewProjectMessage) {
			NewProjectMessage->SetText(FText::GetEmpty());
		}
	}
}

void UMainMenuWidget::RefreshProjects() {
	FillProjects(RecentProjectsBox, 3);
	FillProjects(AllProjectsBox, MAX_int32);
}

//Fill the project box with project cards (most recently open first)
void UMainMenuWidget::FillProjects(UPanelWidget* Box, int32 MaxCount) {
	const UProjectSystem* Projects = GetProjectSystem(*this);
	if (!Box || !Projects || !ProjectCardClass) return;	// ProjectCardClass is WBP_ProjectCard, set in WBP_MainMenu

	Box->ClearChildren();	//Remove old cards
	const TArray<FProjectInfo> List = Projects->GetRecentProjects(MaxCount);
	for (const FProjectInfo& Project : List) {
		//Copy of WBP_ProjectCard showing the project
		UProjectCardWidget* Card = CreateWidget<UProjectCardWidget>(this, ProjectCardClass);
		Card->SetProject(Project);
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
	UProjectSystem* Projects = GetProjectSystem(*this);
	if (!Projects || !ProjectNameBox) return;

	if (!Projects->CreateProject(ProjectNameBox->GetText().ToString()) && NewProjectMessage) {
		NewProjectMessage->SetText(FText::FromString(TEXT("Choose a name that isn't empty and isn't used by another project.")));
	}
}
