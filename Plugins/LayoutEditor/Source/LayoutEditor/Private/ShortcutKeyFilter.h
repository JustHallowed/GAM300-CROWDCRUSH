// Keeps the layout editor's Ctrl shortcuts from also reaching the camera pawn.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Application/IInputProcessor.h"

class UWorld;

/**
 * A Slate input pre-processor that swallows the key-down of the layout editor's Ctrl shortcuts (Ctrl+Z/Y/C/V/D/A) while the
 * game view itself has the keyboard focus (not a UMG text box in it, e.g. the main menu's project name, which keeps its own
 * Ctrl+A/C/V/Z), so the pawn doesn't also act on the letter (Ctrl+D strafed the camera right, Ctrl+A left).
 * Registered after the ImGui overlay's pre-processor, which has already passed the key to ImGui (so UImGuiSystem still sees
 * the shortcut) and has kept it when a text box takes it. Key-ups go through, so a key held before Ctrl is still released.
 */
class FShortcutKeyFilter : public IInputProcessor {
public:
	explicit FShortcutKeyFilter(const UWorld& InWorld) : World(&InWorld) {}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("LayoutEditorShortcutKeyFilter"); }

	/** Makes one for World and registers it after the pre-processors already there; null if Slate isn't running. */
	static TSharedPtr<FShortcutKeyFilter> Register(const UWorld& World);
	/** Removes Filter from Slate (if it's still running) and resets it. */
	static void Unregister(TSharedPtr<FShortcutKeyFilter>& Filter);

private:
	/** The world whose game view must have the keyboard focus (in the editor, other panels keep their own Ctrl shortcuts) */
	TWeakObjectPtr<const UWorld> World;
};
