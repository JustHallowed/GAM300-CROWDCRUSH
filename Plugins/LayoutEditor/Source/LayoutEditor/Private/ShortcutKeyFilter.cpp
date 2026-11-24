#include "ShortcutKeyFilter.h"

#include "Algo/Find.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SViewport.h"

bool FShortcutKeyFilter::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) {
	if (!Event.IsControlDown()) {
		return false;
	}
	// UImGuiSystem::HandleWorldInput's Ctrl shortcuts (keep in step with it)
	static const FKey ShortcutKeys[] = { EKeys::Z, EKeys::Y, EKeys::C, EKeys::V, EKeys::D, EKeys::A };
	const FKey Key = Event.GetKey();
	if (!Algo::Find(ShortcutKeys, Key)) {
		return false;
	}

	const UWorld* GameWorld = World.Get();
	const UGameViewportClient* Viewport = GameWorld ? GameWorld->GetGameViewport() : nullptr;
	const TSharedPtr<SViewport> ViewportWidget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
	// The game view itself, not a widget in it: UMG text boxes are inside the viewport and keep their own Ctrl keys (ImGui's
	// text boxes already took theirs, in the ImGui pre-processor before this one)
	// ImGui's overlay keeps the focus after an ImGui text box is left (it takes it for typing): that's the game view too
	static const FName ImGuiOverlayType(TEXT("SImGuiOverlay"));
	const TSharedPtr<SWidget> Focused = SlateApp.GetKeyboardFocusedWidget();
	return ViewportWidget && Focused && (Focused == ViewportWidget || (Focused->GetType() == ImGuiOverlayType && ViewportWidget->HasAnyUserFocusOrFocusedDescendants()));
}

TSharedPtr<FShortcutKeyFilter> FShortcutKeyFilter::Register(const UWorld& World) {
	if (!FSlateApplication::IsInitialized()) {
		return nullptr;
	}
	TSharedRef<FShortcutKeyFilter> Filter = MakeShared<FShortcutKeyFilter>(World);
	// At the end: the ImGui overlay's pre-processor (at the front) must see the key first
	FSlateApplication::Get().RegisterInputPreProcessor(Filter, INDEX_NONE);
	return Filter;
}

void FShortcutKeyFilter::Unregister(TSharedPtr<FShortcutKeyFilter>& Filter) {
	if (Filter && FSlateApplication::IsInitialized()) {
		FSlateApplication::Get().UnregisterInputPreProcessor(Filter);
	}
	Filter.Reset();
}
