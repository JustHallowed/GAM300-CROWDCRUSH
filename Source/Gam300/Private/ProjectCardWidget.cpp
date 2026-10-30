#include "ProjectCardWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "FileDialogs.h"
#include "MenuWidgets.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ProjectSystem.h"

void UProjectCardWidget::NativeOnInitialized() {
	Super::NativeOnInitialized();

	if (!RemoveButton) {	//Not in WBP_ProjectCard yet: a plain grey one next to Open. Remove this once the Designer has it.
		const FLinearColor Grey(0.25f, 0.25f, 0.25f);
		UButton* Button = MenuWidgets::MakeTextButton(*WidgetTree, TEXT("Remove"), MenuWidgets::RoundedButtonStyle(Grey, Grey * 1.3f));
		if (MenuWidgets::InsertAfter(OpenButton, Button)) {
			RemoveButton = Button;
		}
	}

	if (OpenButton) {	//Open project button
		OpenButton->OnClicked.AddUniqueDynamic(this, &UProjectCardWidget::HandleOpenClicked);
	}
	if (RemoveButton) {
		RemoveButton->OnClicked.AddUniqueDynamic(this, &UProjectCardWidget::HandleRemoveClicked);
	}
}

void UProjectCardWidget::SetProject(const FProjectInfo& InProject) {
	Project = InProject;

	if (TitleText) {
		TitleText->SetText(FText::FromString(Project.Name));
	}
	if (DetailText) {
		// Station levels show their level, project folders where they are
		const FString Opened = Project.LastOpened.GetTicks() > 0 ? Project.LastOpened.ToString(TEXT("%d/%m/%Y, %H:%M")) : TEXT("never");
		const FString Detail = Project.bMissing
			? FString::Printf(TEXT("Not found at %s\nClick Open to locate the .ccproj"), *Project.ProjectFile)
			: FString::Printf(TEXT("%s\nLast opened: %s"), Project.IsStationLevel() ? *FPackageName::GetShortName(Project.MapPath) : *FPaths::GetPath(Project.ProjectFile), *Opened);
		DetailText->SetText(FText::FromString(Detail));
	}
	if (RemoveButton) {
		RemoveButton->SetVisibility(Project.IsStationLevel() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	}
}

void UProjectCardWidget::HandleOpenClicked() {
	UProjectSystem* Projects = UProjectSystem::Get(this);
	if (!Projects) return;

	FString Error;
	// Checked again now: the folder may have been moved since the card was made
	const bool bMissing = Project.bMissing || (!Project.IsStationLevel() && !FPaths::FileExists(Project.ProjectFile));
	if (!bMissing) {
		Projects->OpenProject(Project, Error);
	} else {
		// Ask where it is now
		FString NewProjectFile;
		const FString Title = FString::Printf(TEXT("Where is %s now?"), *Project.Name);
		if (FileDialogs::OpenFile(GetWorld(), *Title, MenuWidgets::ProjectFileFilter, Projects->GetNewProjectLocation(), NewProjectFile, Error)) {
			Projects->RelocateProject(Project, NewProjectFile, Error);
		}
	}
	if (!Error.IsEmpty()) {	//Empty: it opened, or the user cancelled the dialog
		OnOpenFailed.ExecuteIfBound(Error);
	}
}

void UProjectCardWidget::HandleRemoveClicked() {
	if (UProjectSystem* Projects = UProjectSystem::Get(this)) {
		Projects->RemoveProject(Project);
		OnRemoved.ExecuteIfBound();
	}
}
