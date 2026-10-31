#include "MenuWidgets.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Styling/CoreStyle.h"

namespace {
	FSlateBrush RoundedBrush(const FLinearColor& Fill) {
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.TintColor = FSlateColor(Fill);
		Brush.OutlineSettings = FSlateBrushOutlineSettings(4.f, FSlateColor(FLinearColor::Transparent), 0.f);
		Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		return Brush;
	}
}

FButtonStyle MenuWidgets::RoundedButtonStyle(const FLinearColor& Fill, const FLinearColor& Hover) {
	FButtonStyle Style;
	Style.SetNormal(RoundedBrush(Fill));
	Style.SetHovered(RoundedBrush(Hover));
	Style.SetPressed(RoundedBrush(Hover * 0.9f));
	Style.SetNormalPadding(FMargin(16.f, 8.f));
	Style.SetPressedPadding(FMargin(16.f, 9.f, 16.f, 7.f));
	return Style;
}

UButton* MenuWidgets::MakeTextButton(UWidgetTree& WidgetTree, const FString& Label, const FButtonStyle& Style) {
	UTextBlock* Text = WidgetTree.ConstructWidget<UTextBlock>();
	Text->SetText(FText::FromString(Label));
	Text->SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 12));

	UButton* Button = WidgetTree.ConstructWidget<UButton>();
	Button->SetStyle(Style);
	Button->AddChild(Text);
	return Button;
}

bool MenuWidgets::InsertAfter(UWidget* Sibling, UWidget* Widget) {
	UPanelWidget* Parent = Sibling ? Sibling->GetParent() : nullptr;
	if (!Parent || !(Parent->IsA<UVerticalBox>() || Parent->IsA<UHorizontalBox>())) {
		return false;
	}
	Parent->InsertChildAt(Parent->GetChildIndex(Sibling) + 1, Widget);
	return true;
}
