#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "ProjectSystem.h"
#include "ProjectCardWidget.generated.h"

class UButton;
class UTextBlock;

/**
 * One project in the start menu: title, details and an Open Project button.
 * The look is designed in WBP_ProjectCard, a Widget Blueprint made from this class; its widgets named TitleText,
 * DetailText and OpenButton are used automatically.
 */
UCLASS()
class GAM300_API UProjectCardWidget : public UUserWidget {
	GENERATED_BODY()

public:
	void SetProject(const FProjectInfo& InProject);

protected:
	virtual void NativeOnInitialized() override;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> TitleText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> DetailText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UButton> OpenButton;

private:
	UFUNCTION()
	void HandleOpenClicked();

	FProjectInfo Project;
};
