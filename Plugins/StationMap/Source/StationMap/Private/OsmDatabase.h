// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

class FSQLiteDatabase;

/**
 * Access to the map database, for AOsmMapActor and the tile loader (OsmTiles).
 *
 * SQLite's Unreal file layer opens a writable database file with an exclusive write handle, so a second connection to
 * it fails while one is open. Every open-query-close of the map database (tile loads on worker threads, the game
 * thread reading footprints and stations) holds one lock, so only one connection is open at a time.
 */
namespace OsmDatabase
{
	// Opens Path read-only under the lock, runs Use, closes it. False if it can't be opened.
	bool WithDatabase(const FString& Path, TFunctionRef<void(FSQLiteDatabase&)> Use);

	// A database file that opens: Path itself, or else a copy of it in CopyFolder. SQLite's Unreal file layer opens a
	// file with write access unless the file itself is marked read-only, so a read-only open fails in a folder the user
	// can't write to (e.g. Program Files). The copy is refreshed whenever the original's time or size differs (a split
	// map's files must match each other). Empty if neither opens. Copying is synchronous: all of Singapore is about
	// 210 MB, copied the first time the map opens in such an install.
	FString OpenableFile(const FString& Path, const FString& CopyFolder);

	// Databases built before a table was added (and the prof's, which has no stations) don't have it. Check before
	// querying it, as preparing a statement on a missing table logs an error.
	bool HasTable(FSQLiteDatabase& Db, const TCHAR* Table);
}
