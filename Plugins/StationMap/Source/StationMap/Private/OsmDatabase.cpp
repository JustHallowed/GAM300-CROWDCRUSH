// Fill out your copyright notice in the Description page of Project Settings.

#include "OsmDatabase.h"

#include "HAL/FileManager.h"
#include "OsmMapLog.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "SQLiteDatabase.h"
#include "SQLitePreparedStatement.h"

namespace
{
	FCriticalSection& DatabaseLock()
	{
		static FCriticalSection Lock;
		return Lock;
	}
}

bool OsmDatabase::WithDatabase(const FString& Path, TFunctionRef<void(FSQLiteDatabase&)> Use)
{
	FScopeLock ScopeLock(&DatabaseLock());
	FSQLiteDatabase Db;
	if (!Db.Open(*Path, ESQLiteDatabaseOpenMode::ReadOnly)) return false;
	Use(Db);
	Db.Close();
	return true;
}

FString OsmDatabase::OpenableFile(const FString& Path, const FString& CopyFolder)
{
	if (WithDatabase(Path, [](FSQLiteDatabase&) {})) return Path;
	if (!FPaths::FileExists(Path)) return FString();

	IFileManager& Files = IFileManager::Get();
	const FString Copy = FPaths::ConvertRelativePathToFull(CopyFolder / FPaths::GetCleanFilename(Path));
	{
		FScopeLock ScopeLock(&DatabaseLock());
		if (!FPaths::FileExists(Copy) || Files.GetTimeStamp(*Copy) != Files.GetTimeStamp(*Path) || Files.FileSize(*Copy) != Files.FileSize(*Path))
		{
			if (Files.Copy(*Copy, *Path) != COPY_OK) return FString();
			// The copy takes the original's time, so a newer or older original (an update installed with its own times)
			// is noticed next time
			if (!Files.SetTimeStamp(*Copy, Files.GetTimeStamp(*Path)))
			{
				UE_LOG(LogOsmMap, Warning, TEXT("Can't set the time of %s: it will be copied again next time"), *Copy);
			}
		}
	}
	return WithDatabase(Copy, [](FSQLiteDatabase&) {}) ? Copy : FString();
}

bool OsmDatabase::HasTable(FSQLiteDatabase& Db, const TCHAR* Table)
{
	FSQLitePreparedStatement St(Db, TEXT("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?"));
	St.SetBindingValueByIndex(1, Table);
	return St.Step() == ESQLitePreparedStatementStepResult::Row;
}
