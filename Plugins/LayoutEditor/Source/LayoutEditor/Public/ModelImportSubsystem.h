// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Misc/SecureHash.h"
#include "Subsystems/WorldSubsystem.h"
#include "ModelImportSubsystem.generated.h"

class SWidget;
class UGameViewportClient;
class ULayoutEditorSystem;
class UStaticMesh;

/** Fired after the user imported a model (or picked one already imported), with its index in ULayoutEditorSystem::GetObjectTypes(). */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnModelImported, int32 /*TypeIndex*/);

/**
 * Imports .gltf / .glb models at runtime (glTFRuntime plugin) and adds each one to the Layout Editor's Add palette
 * as a new placeable type. Files come from a Windows Open dialog (OpenFileDialog) or are dragged from Explorer
 * onto the game window (a Slate drop target this subsystem adds to the viewport). Contains no ImGui code: the
 * ImGui panel calls these functions.
 *
 * Imported files are copied to Saved/ImportedModels/<type name>/ and loaded again on every startup, so they stay in
 * the palette until the user removes them. The folder name is the type name, so saved layouts find them again.
 * At startup, folders that are readable but don't load are moved to Saved/ImportedModels_Broken/; folders that are
 * locked, or whose name isn't usable as a type name, are skipped and reported in the panel.
 */
UCLASS()
class LAYOUTEDITOR_API UModelImportSubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	/** Shows the Windows Open dialog for glTF models. Returns false if the user cancelled or it failed. Blocks until the dialog closes. */
	bool OpenFileDialog(FString& OutPath);

	/** How an ImportModel call went; GetLastMessage has the details */
	enum class EImportResult : uint8 {
		Imported,
		/** The same model is already in the palette; that type is used instead */
		AlreadyImported,
		/** Usable now, but the cached copy is missing or incomplete */
		ImportedWithWarning,
		Failed,
	};

	/**
	 * Loads the model at Path as one static mesh, keeps a copy in the cache and adds it as a placeable type.
	 * A model that was already imported isn't added twice. On success OnModelImported fires with the type's index.
	 */
	EImportResult ImportModel(const FString& Path);

	/**
	 * ImportModel without firing OnModelImported (so the UI doesn't start placing it), e.g. when loading a layout.
	 * OutTypeIndex is the new type, or the existing one if the model was already imported; INDEX_NONE on failure.
	 */
	EImportResult ImportModel(const FString& Path, int32& OutTypeIndex);

	/** ImportModel for each file, with one message summing up the results. */
	void ImportModels(const TArray<FString>& Paths);

	/**
	 * Deletes the model's placed objects, takes it out of the palette and deletes its cached copy, so it doesn't load on
	 * startup. If the cached copy can't be deleted (e.g. a file in it is open elsewhere), nothing is removed.
	 */
	void RemoveModel(int32 TypeIndex);

	/** True if the type is an imported model (and so can be removed). */
	bool IsImportedType(int32 TypeIndex) const { return CachedModels.Contains(TypeIndex); }

	/** The imported type whose model has this hash, or INDEX_NONE. */
	int32 FindModelByHash(const FMD5Hash& Hash) const;

	/** The imported model's hash (invalid if it isn't an imported type, or its file couldn't be read). */
	FMD5Hash GetModelHash(int32 TypeIndex) const;

	/** The imported model's folder in the cache, or empty if it isn't an imported type or has no complete copy there. */
	FString GetModelFolder(int32 TypeIndex) const;

	/** File name of the first .gltf/.glb in Folder (alphabetically), or empty if there is none. */
	static FString FindModelFile(const FString& Folder);

	/**
	 * Parses a hash written with LexToString. Returns false for anything but exactly 32 hex digits: the engine's
	 * parser asserts on other text, which a damaged or hand-edited file must not be able to trigger.
	 */
	static bool HashFromString(const FString& Text, FMD5Hash& OutHash);

	/** True if Path has a file extension this importer accepts (.gltf, .glb). */
	static bool IsModelFile(const FString& Path);

	/**
	 * Saved models are loaded one per frame after startup (see BeginLoadCachedModels). This loads the rest right now.
	 * Called before anything that needs the whole palette (importing, loading a layout); does nothing when none are left.
	 */
	void FlushPendingLoads();

	/** Result of the last import, removal or startup load, for the UI */
	const FString& GetLastMessage() const { return LastMessage; }
	bool IsLastMessageError() const { return bLastMessageIsError; }

	FOnModelImported OnModelImported;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;

	/** Loads the cached models and adds the drag-and-drop target to the game viewport. */
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

private:
	/** An imported model's copy in the cache */
	struct FCachedModel {
		/**
		 * Saved/ImportedModels/<type name>, or empty if the copy couldn't be made (the model then lasts this session only).
		 * Can be a partial copy left after a failed import (see bComplete), kept so RemoveModel can still delete it.
		 */
		FString Folder;
		/** Folder holds a copy that loads (made by a successful import, or loaded at startup) */
		bool bComplete = false;
		/** MD5 of the model file and the files it refers to, to recognise the same model imported again */
		FMD5Hash Hash;
	};

	/** Loads the model at Path as one static mesh. Returns null and sets OutError on failure. */
	UStaticMesh* LoadMesh(const FString& Path, FString& OutError);

	/**
	 * Lists the models in Saved/ImportedModels (oldest import first) and starts adding them to the palette, one per frame,
	 * so a few large models don't freeze the start of the game.
	 */
	void BeginLoadCachedModels();

	/** Adds the next listed model to the palette. Returns false when none are left (and reports the outcome). */
	bool LoadNextCachedModel();

	/** Logs and shows what the startup load skipped or moved aside. */
	void FinishLoadCachedModels();

	void StopLoadTicker();

	ULayoutEditorSystem* GetLayout() const;

	/**
	 * Copies the model file and the files it refers to (ReferencedFiles, relative to its folder) into Folder.
	 * Returns false if the model file couldn't be copied; sets bOutMissingFiles if a referenced file couldn't.
	 */
	static bool CopyToCache(const FString& Path, const TArray<FString>& ReferencedFiles, const FString& Folder, bool& bOutMissingFiles);

	/**
	 * Deletes a model's folder in the cache: renames it out of the cache first (all or nothing), then deletes it.
	 * Returns false, with nothing changed, if it couldn't be renamed. Refuses anything that isn't a folder inside the cache.
	 */
	static bool DeleteCacheFolder(const FString& Folder);

	/**
	 * MD5 of the model file followed by its referenced files (relative to its folder; missing ones are left out).
	 * Invalid if the model file itself can't be read.
	 */
	static FMD5Hash HashModel(const FString& Path, const TArray<FString>& ReferencedFiles);

	/** The hash saved next to a cached model at import, or computed (and saved) if there is none. */
	static FMD5Hash LoadCachedHash(const FString& Folder, const FString& ModelPath);
	static void SaveCachedHash(const FString& Folder, const FMD5Hash& Hash);

	/** When the model was imported (UTC ticks, saved next to it); the folder's creation time if there is no valid file. Orders the palette at startup. */
	static int64 LoadImportTime(const FString& Folder);
	static void SaveImportTime(const FString& Folder);

	/** A palette name made from a file name: something the UI can show and Windows can use as a folder name */
	static FString MakeTypeName(const FString& BaseName);

	static FString GetCacheRoot();

	void SetMessage(const FString& Message, bool bIsError);

	/** Imported models by type index */
	TMap<int32, FCachedModel> CachedModels;

	/** Invisible full-viewport widget that accepts files dropped from Explorer, and the viewport it was added to */
	TSharedPtr<SWidget> DropTarget;
	TWeakObjectPtr<UGameViewportClient> DropTargetViewport;

	/** Startup load in progress: the cached model folders (type names) not loaded yet, and what went wrong so far */
	TArray<FString> PendingFolders;
	int32 PendingTotal = 0;
	TArray<FString> BrokenModels, SkippedModels;
	FTSTicker::FDelegateHandle LoadTickerHandle;

	FString LastMessage;
	bool bLastMessageIsError = false;
};
