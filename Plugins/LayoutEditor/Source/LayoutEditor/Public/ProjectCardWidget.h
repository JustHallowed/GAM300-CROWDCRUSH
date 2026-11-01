#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "ProjectFiles.h"
#include "ProjectCardWidget.generated.h"

class UButton;
class UTextBlock;

DECLARE_DELEGATE_OneParam(FOnProjectOpenFailed, const FString& /*Error*/);

/**
 * One project in the start menu: title, details, and Open and Remove buttons.
 * The look is designed in WBP_ProjectCard, a Widget Blueprint made from this class; its widgets named TitleText,
 * DetailText, OpenButton and RemoveButton are used automatically. Without a RemoveButton, one is made in code after
 * OpenButton (if that is in a vertical or horizontal box).
 * A project folder that isn't where the list says asks for its new place when opened.
 */
UCLASS()
class LAYOUTEDITOR_API UProjectCardWidget : public UUserWidget {
	GENERATED_BODY()

public:
	void SetProject(const FProjectInfo& InProject);

	/** Opening the project failed; the menu shows why */
	FOnProjectOpenFailed OnOpenFailed;

	/** The project was taken off the list; the menu refills it */
	FSimpleDelegate OnRemoved;

protected:
	virtual void NativeOnInitialized() override;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> TitleText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> DetailText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UButton> OpenButton;

	/** Takes a project folder off the list (the folder stays). Hidden for stations. */
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UButton> RemoveButton;

private:
	UFUNCTION()
	void HandleOpenClicked();

	UFUNCTION()
	void HandleRemoveClicked();

	FProjectInfo Project;
};
