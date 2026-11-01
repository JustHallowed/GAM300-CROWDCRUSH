#pragma once
#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"

class UButton;
class UWidget;
class UWidgetTree;

/** Small helpers for the start menu's widgets (UMainMenuWidget, UProjectCardWidget), only used inside this module */
namespace MenuWidgets {
	/** Filter for FileDialogs::OpenFile showing project files (.ccproj) */
	inline const TCHAR* const ProjectFileFilter = TEXT("CrowdCrush projects (*.ccproj)\0*.ccproj\0");

	/** A rounded-box button look: Fill normally, Hover when hovered (slightly darker when pressed) */
	FButtonStyle RoundedButtonStyle(const FLinearColor& Fill, const FLinearColor& Hover);

	/** A button with a text label, for controls made in code when the Widget Blueprint doesn't have them */
	UButton* MakeTextButton(UWidgetTree& WidgetTree, const FString& Label, const FButtonStyle& Style);

	/** Puts Widget right after Sibling when Sibling is in a vertical or horizontal box (anywhere else it would need a position). */
	bool InsertAfter(UWidget* Sibling, UWidget* Widget);
}
