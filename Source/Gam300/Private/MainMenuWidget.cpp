#include "MainMenuWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/WidgetSwitcher.h"
#include "Engine/GameInstance.h"
#include "ProjectCardWidget.h"
#include "ProjectSystem.h"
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

	//Connect each button to what it does
	if (HomeButton) HomeButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleHomeClicked);
	if (NewProjectButton) NewProjectButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleNewProjectClicked);
	if (MyProjectsButton) MyProjectsButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleMyProjectsClicked);
	if (GettingStartedButton) GettingStartedButton->OnClicked.AddUniqueDynamic(this, &UMainMenuWidget::HandleGettingStartedClicked);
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

void UMainMenuWidget::HandleCreateProjectClicked() {
	UProjectSystem* Projects = GetProjectSystem(*this);
	if (!Projects || !ProjectNameBox) return;

	if (!Projects->CreateProject(ProjectNameBox->GetText().ToString()) && NewProjectMessage) {
		NewProjectMessage->SetText(FText::FromString(TEXT("Choose a name that isn't empty and isn't used by another project.")));
	}
}
