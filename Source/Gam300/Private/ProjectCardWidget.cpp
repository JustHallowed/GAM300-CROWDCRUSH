#include "ProjectCardWidget.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "Misc/PackageName.h"

void UProjectCardWidget::NativeOnInitialized() {
	Super::NativeOnInitialized();

	if (OpenButton) {	//Open project button
		OpenButton->OnClicked.AddUniqueDynamic(this, &UProjectCardWidget::HandleOpenClicked);
	}
}

void UProjectCardWidget::SetProject(const FProjectInfo& InProject) {
	Project = InProject;

	if (TitleText) {
		TitleText->SetText(FText::FromString(Project.Name));
	}
	if (DetailText) {
		const FString Opened = Project.LastOpened.GetTicks() > 0 ? Project.LastOpened.ToString(TEXT("%d/%m/%Y, %H:%M")) : TEXT("never");
		DetailText->SetText(FText::FromString(FString::Printf(TEXT("%s\nLast opened: %s"), *FPackageName::GetShortName(Project.MapPath), *Opened)));
	}
}

void UProjectCardWidget::HandleOpenClicked() {
	if (UProjectSystem* Projects = GetGameInstance() ? GetGameInstance()->GetSubsystem<UProjectSystem>() : nullptr) {
		Projects->OpenProject(Project.Name);
	}
}
