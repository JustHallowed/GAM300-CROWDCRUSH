// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace FolderUtils {
	/**
	 * Moves (renames) the folder From to To in one step, creating To's parent folder if needed. Fails, changing nothing,
	 * if To exists or something in From is in use. No retries, which would stall for seconds per locked folder.
	 */
	inline bool MoveFolder(const FString& From, const FString& To) {
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(To), true);
		return IFileManager::Get().Move(*To, *From, /*bReplace*/ false, /*bEvenIfReadOnly*/ false, /*bAttributes*/ false, /*bDoNotRetryOrError*/ true);
	}
}
