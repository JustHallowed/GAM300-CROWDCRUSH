// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

class UWorld;

/**
 * Windows Open / folder dialogs that work in the packaged .exe (the engine's DesktopPlatform module is editor-only).
 * Each one blocks until the dialog closes and is owned by World's game window, so it stays on top of it.
 * They return false when the user cancels (OutError empty) or the dialog fails (OutError says why). Other platforms: always false.
 */
namespace FileDialogs {
	/**
	 * Picks an existing file. Filter is pairs of "description\0pattern\0" ended by an extra \0, e.g.
	 * TEXT("Projects (*.ccproj)\0*.ccproj\0"). StartFolder may be empty.
	 */
	LAYOUTEDITOR_API bool OpenFile(const UWorld* World, const TCHAR* Title, const TCHAR* Filter, const FString& StartFolder, FString& OutPath, FString& OutError);

	/** Picks an existing folder. Starts in StartFolder if it exists. */
	LAYOUTEDITOR_API bool PickFolder(const UWorld* World, const TCHAR* Title, const FString& StartFolder, FString& OutFolder, FString& OutError);
}
