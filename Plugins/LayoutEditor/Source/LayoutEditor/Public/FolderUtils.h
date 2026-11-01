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

	/**
	 * Name made usable as a Windows folder name that stays the same when read back: trimmed, without trailing dots and
	 * spaces (Windows drops them), and with ReservedSuffix added to device names Windows doesn't allow (CON, COM1, ...).
	 * Doesn't remove characters invalid in file names. Empty if nothing is left.
	 */
	inline FString MakeSafeFolderName(const FString& Name, const TCHAR* ReservedSuffix) {
		FString Safe = Name.TrimStartAndEnd();
		while (Safe.EndsWith(TEXT(".")) || Safe.EndsWith(TEXT(" "))) {
			Safe.LeftChopInline(1);
		}

		static const TCHAR* const ReservedNames[] = {
			TEXT("CON"), TEXT("PRN"), TEXT("AUX"), TEXT("NUL"),
			TEXT("COM1"), TEXT("COM2"), TEXT("COM3"), TEXT("COM4"), TEXT("COM5"), TEXT("COM6"), TEXT("COM7"), TEXT("COM8"), TEXT("COM9"),
			TEXT("LPT1"), TEXT("LPT2"), TEXT("LPT3"), TEXT("LPT4"), TEXT("LPT5"), TEXT("LPT6"), TEXT("LPT7"), TEXT("LPT8"), TEXT("LPT9"),
		};
		FString Stem, Extension;
		Safe.Split(TEXT("."), &Stem, &Extension);	// "CON.old" is reserved too
		const FString& Device = Stem.IsEmpty() ? Safe : Stem;
		for (const TCHAR* Reserved : ReservedNames) {
			if (Device.Equals(Reserved, ESearchCase::IgnoreCase)) {
				return Safe + ReservedSuffix;
			}
		}
		return Safe;
	}

	/**
	 * A path as stored in lists and compared: full, forward slashes, no doubled slashes. Network paths keep their
	 * leading "//" (FPaths::RemoveDuplicateSlashes on the whole path would turn //server/share into /server/share,
	 * a folder on the current drive), as FPaths::ValidatePath does.
	 */
	inline FString NormalizePath(const FString& Path) {
		FString Normalized = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Normalized);
		FString Rest = Normalized.Mid(2);
		FPaths::RemoveDuplicateSlashes(Rest);
		return Normalized.Left(2) + Rest;
	}

	/** The same file or folder (either slash, Windows' case-insensitive names) */
	inline bool IsSamePath(const FString& A, const FString& B) {
		return NormalizePath(A).Equals(NormalizePath(B), ESearchCase::IgnoreCase);
	}
}
