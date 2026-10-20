// Fill out your copyright notice in the Description page of Project Settings.

#include "ModelImportSubsystem.h"

#include "Dom/JsonObject.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "glTFRuntimeAsset.h"
#include "glTFRuntimeFunctionLibrary.h"
#include "HAL/FileManager.h"
#include "Input/DragAndDrop.h"
#include "LayoutEditorSystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshResources.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogModelImport, Log, All);

namespace {
	/** Next to each cached model: the hash computed at import, so it stays the same even if the copy is incomplete */
	const TCHAR* const HashFileName = TEXT("ModelHash.md5");
	/** Next to each cached model: when it was imported (UTC ticks), to keep the palette in import order */
	const TCHAR* const ImportTimeFileName = TEXT("ImportTime.txt");

	/**
	 * Covers the game viewport and accepts .gltf/.glb files dragged in from Explorer. The Windows window already passes
	 * external drags to Slate; nothing else in the game viewport accepts them. Only drag-and-drop is handled here:
	 * mouse events stay unhandled and go on to the viewport as before.
	 */
	class SModelDropTarget : public SCompoundWidget {
	public:
		SLATE_BEGIN_ARGS(SModelDropTarget) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, UModelImportSubsystem* InImporter) {
			Importer = InImporter;
		}

		// Handled = Windows shows the "copy" cursor; unhandled = the "no drop" cursor
		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override {
			return GetModelFiles(DragDropEvent).IsEmpty() ? FReply::Unhandled() : FReply::Handled();
		}

		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override {
			const TArray<FString> Files = GetModelFiles(DragDropEvent);
			if (Files.IsEmpty() || !Importer.IsValid()) {
				return FReply::Unhandled();
			}

			Importer->ImportModels(Files);
			return FReply::Handled();
		}

	private:
		/** The .gltf/.glb files in a drag from Explorer (other files and non-file drags are ignored) */
		static TArray<FString> GetModelFiles(const FDragDropEvent& DragDropEvent) {
			TArray<FString> Files;
			const TSharedPtr<FExternalDragOperation> Operation = DragDropEvent.GetOperationAs<FExternalDragOperation>();
			if (Operation.IsValid() && Operation->HasFiles()) {
				Files = Operation->GetFiles().FilterByPredicate(&UModelImportSubsystem::IsModelFile);
			}
			return Files;
		}

		TWeakObjectPtr<UModelImportSubsystem> Importer;
	};

	bool IsGltfFile(const FString& Path) {
		return FPaths::GetExtension(Path).Equals(TEXT("gltf"), ESearchCase::IgnoreCase);
	}

	/**
	 * The model's glTF JSON: the whole file for a .gltf, the first chunk for a .glb. A .glb is laid out as a 12-byte
	 * header ("glTF", version, total length), then chunks of (length, type, data); the first chunk is the JSON.
	 */
	bool LoadModelJson(const FString& Path, FString& OutJson) {
		if (IsGltfFile(Path)) {
			return FFileHelper::LoadFileToString(OutJson, *Path);
		}

		const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
		uint32 Header[5] = {};	// magic, version, total length, first chunk's length, first chunk's type
		if (!Reader || Reader->TotalSize() < static_cast<int64>(sizeof(Header))) {
			return false;
		}
		Reader->Serialize(Header, sizeof(Header));

		constexpr uint32 GlbMagic = 0x46546C67;		// "glTF"
		constexpr uint32 JsonChunkType = 0x4E4F534A;	// "JSON"
		const uint32 JsonLength = Header[3];
		if (Header[0] != GlbMagic || Header[4] != JsonChunkType || JsonLength > static_cast<uint64>(Reader->TotalSize()) - sizeof(Header)) {
			return false;
		}

		TArray<uint8> Utf8Json;
		Utf8Json.SetNumUninitialized(JsonLength);
		Reader->Serialize(Utf8Json.GetData(), JsonLength);
		const auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Utf8Json.GetData()), JsonLength);
		OutJson = FString(Converted.Length(), Converted.Get());
		return !Reader->IsError();
	}

	/** The uris the model refers to for its buffers and images, except embedded "data:" uris (and a .glb's own binary chunk, which has no uri) */
	TArray<FString> GetReferencedUris(const FString& ModelPath) {
		TArray<FString> Uris;
		FString Json;
		TSharedPtr<FJsonObject> Root;
		if (!LoadModelJson(ModelPath, Json) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root) {
			return Uris;
		}

		// glTF layout: { "buffers": [ { "uri": "Box0.bin" } ], "images": [ { "uri": "Tex.png" } ] }
		for (const TCHAR* Section : { TEXT("buffers"), TEXT("images") }) {
			const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
			if (!Root->TryGetArrayField(Section, Entries)) {
				continue;
			}
			for (const TSharedPtr<FJsonValue>& Entry : *Entries) {
				const TSharedPtr<FJsonObject>* EntryObject = nullptr;
				FString Uri;
				if (Entry->TryGetObject(EntryObject) && (*EntryObject)->TryGetStringField(TEXT("uri"), Uri) && !Uri.StartsWith(TEXT("data:"))) {
					Uris.AddUnique(Uri);
				}
			}
		}
		return Uris;
	}

	/**
	 * The path, relative to the model's folder, of the file Uri refers to, found the way glTFRuntime finds images:
	 * the uri as written, or URL-decoded if that doesn't exist (exporters write "My%20Texture.png" for "My Texture.png").
	 * (glTFRuntime looks buffers up only as written, so a buffer that needs decoding already fails to import.)
	 * Returns false for a uri that points outside the folder (absolute, or with a ".." step), which isn't cached.
	 * The checks run on the decoded path, since that is what gets copied ("%2E%2E%2F" decodes to "../").
	 */
	bool ResolveReferencedFile(const FString& SourceFolder, const FString& Uri, FString& OutRelativePath) {
		OutRelativePath = Uri;
		if (Uri.Contains(TEXT("%")) && !FPaths::FileExists(SourceFolder / Uri)) {
			OutRelativePath = FGenericPlatformHttp::UrlDecode(Uri);
		}

		if (OutRelativePath.IsEmpty() || !FPaths::IsRelative(OutRelativePath) || OutRelativePath.Contains(TEXT(":"))) {
			return false;
		}

		static const TCHAR* const Separators[] = { TEXT("/"), TEXT("\\") };
		TArray<FString> Steps;
		OutRelativePath.ParseIntoArray(Steps, Separators, UE_ARRAY_COUNT(Separators));
		return !Steps.Contains(TEXT(".."));
	}

	/** The files a model refers to that sit inside its folder, as paths relative to it. bOutSkipped: some point outside it. */
	TArray<FString> GetReferencedFiles(const FString& ModelPath, bool& bOutSkipped) {
		bOutSkipped = false;
		TArray<FString> Files;
		const FString SourceFolder = FPaths::GetPath(ModelPath);
		for (const FString& Uri : GetReferencedUris(ModelPath)) {
			FString RelativePath;
			if (ResolveReferencedFile(SourceFolder, Uri, RelativePath)) {
				Files.AddUnique(RelativePath);
			} else {
				bOutSkipped = true;
			}
		}
		return Files;
	}

	/** BaseName, or BaseName (2), (3)... : the first name that is neither a palette type nor a folder in Root */
	FString MakeUniqueName(const ULayoutEditorSystem& Layout, const FString& Root, const FString& BaseName) {
		FString Name = BaseName;
		for (int32 Suffix = 2; Layout.FindObjectType(Name) != INDEX_NONE || IFileManager::Get().DirectoryExists(*(Root / Name)); ++Suffix) {
			Name = FString::Printf(TEXT("%s (%d)"), *BaseName, Suffix);
		}
		return Name;
	}

	/** Moves a folder; a failed move changes nothing. No retries, which would stall startup for seconds per folder. */
	bool MoveFolder(const FString& From, const FString& To) {
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(To), true);
		return IFileManager::Get().Move(*To, *From, false, false, false, true);
	}

	/** True if the file can be opened for reading right now (it may be locked by antivirus, sync tools or another copy of the app) */
	bool CanReadFile(const FString& Path) {
		return TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent)).IsValid();
	}
}

bool UModelImportSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UModelImportSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	BeginLoadCachedModels();

	if (UGameViewportClient* GameViewport = InWorld.GetGameViewport()) {
		DropTarget = SNew(SModelDropTarget, this);
		DropTargetViewport = GameViewport;
		// Lowest Z order, so UI added on top of the viewport still gets clicks and drops first
		GameViewport->AddViewportWidgetContent(DropTarget.ToSharedRef(), TNumericLimits<int32>::Lowest());
	}
}

void UModelImportSubsystem::Deinitialize() {
	StopLoadTicker();
	PendingFolders.Reset();

	// The viewport may already be gone when the world is torn down; its widgets go with it then
	if (DropTarget.IsValid() && DropTargetViewport.IsValid()) {
		DropTargetViewport->RemoveViewportWidgetContent(DropTarget.ToSharedRef());
	}
	DropTarget.Reset();

	Super::Deinitialize();
}

bool UModelImportSubsystem::OpenFileDialog(FString& OutPath) {
#if PLATFORM_WINDOWS
	// Owned by the game window so the dialog stays on top of it
	HWND OwnerWindow = nullptr;
	if (const UGameViewportClient* GameViewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr) {
		const TSharedPtr<SWindow> Window = GameViewport->GetWindow();
		if (Window.IsValid() && Window->GetNativeWindow().IsValid()) {
			OwnerWindow = static_cast<HWND>(Window->GetNativeWindow()->GetOSWindowHandle());
		}
	}

	// Long enough for any path Windows allows, so a long path isn't mistaken for Cancel
	TArray<WCHAR> FileName;
	FileName.SetNumZeroed(32768);

	OPENFILENAMEW Params = {};
	Params.lStructSize = sizeof(Params);
	Params.hwndOwner = OwnerWindow;
	// Pairs of "description\0pattern\0", ended by an extra \0
	Params.lpstrFilter = L"glTF models (*.gltf, *.glb)\0*.gltf;*.glb\0All files (*.*)\0*.*\0";
	Params.lpstrFile = FileName.GetData();
	Params.nMaxFile = FileName.Num();
	Params.lpstrTitle = L"Import model";
	Params.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

	// The dialog can change the process's working directory (OFN_NOCHANGEDIR doesn't stop it for Open dialogs), so put
	// it back afterwards. The first call asks for the length, which includes the terminating zero.
	TArray<WCHAR> WorkingDirectory;
	WorkingDirectory.SetNumZeroed(GetCurrentDirectoryW(0, nullptr));
	const bool bSavedWorkingDirectory = WorkingDirectory.Num() > 0
		&& GetCurrentDirectoryW(WorkingDirectory.Num(), WorkingDirectory.GetData()) == static_cast<DWORD>(WorkingDirectory.Num() - 1);

	const bool bPicked = GetOpenFileNameW(&Params) != 0;

	if (bSavedWorkingDirectory) {
		SetCurrentDirectoryW(WorkingDirectory.GetData());
	}

	if (!bPicked) {
		// Zero means the user cancelled
		if (const DWORD Error = CommDlgExtendedError()) {
			SetMessage(FString::Printf(TEXT("Couldn't open the file dialog (error 0x%x)"), Error), true);
		}
		return false;
	}

	OutPath = FileName.GetData();
	return true;
#else
	return false;
#endif
}

UStaticMesh* UModelImportSubsystem::LoadMesh(const FString& Path, FString& OutError) {
	const FString FileName = FPaths::GetCleanFilename(Path);

	UglTFRuntimeAsset* Asset = UglTFRuntimeFunctionLibrary::glTFLoadAssetFromFilename(Path, false, FglTFRuntimeConfig());
	if (!Asset) {
		OutError = FString::Printf(TEXT("Could not read %s"), *FileName);
		return nullptr;
	}

	// A file with only cameras, lights or empty nodes: don't build an empty mesh
	if (Asset->GetNumMeshes() == 0) {
		OutError = FString::Printf(TEXT("%s has no mesh"), *FileName);
		return nullptr;
	}

	FglTFRuntimeStaticMeshConfig MeshConfig;
	// Pivot at the centre like the engine basic shapes, so SpawnObject stands it on the floor
	MeshConfig.PivotPosition = EglTFRuntimePivotPosition::Center;
	// Collide with the model's own triangles, so mouse traces can select it. The collision is cooked from the mesh's
	// vertices, which need CPU access: without it a packaged build throws them away once they're on the GPU.
	// The Outer (in a game world) only stops glTFRuntime logging an error about this setup.
	MeshConfig.bBuildComplexCollision = true;
	MeshConfig.CollisionComplexity = CTF_UseComplexAsSimple;
	MeshConfig.bAllowCPUAccess = true;
	MeshConfig.Outer = this;
	// Without this the mesh isn't relevant to navigation: the navmesh isn't cut and agents walk through it
	MeshConfig.bBuildNavCollision = true;

	// Empty node name: every node of the first scene, merged into one mesh
	UStaticMesh* Mesh = Asset->LoadStaticMeshRecursive(FString(), {}, MeshConfig);

	// The meshes may not be used by any node of the scene, which also gives an empty (invisible, unselectable) mesh
	const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
	if (!RenderData || RenderData->LODResources.Num() == 0 || RenderData->LODResources[0].GetNumVertices() == 0) {
		OutError = FString::Printf(TEXT("%s has no mesh"), *FileName);
		return nullptr;
	}

	return Mesh;
}

UModelImportSubsystem::EImportResult UModelImportSubsystem::ImportModel(const FString& Path) {
	int32 TypeIndex = INDEX_NONE;
	const EImportResult Result = ImportModel(Path, TypeIndex);
	if (TypeIndex != INDEX_NONE) {
		OnModelImported.Broadcast(TypeIndex);
	}
	return Result;
}

UModelImportSubsystem::EImportResult UModelImportSubsystem::ImportModel(const FString& Path, int32& OutTypeIndex) {
	OutTypeIndex = INDEX_NONE;
	// The hash check below must see every saved model, or a model still waiting to load would be added a second time
	FlushPendingLoads();
	ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		SetMessage(TEXT("Can't import models in this world"), true);
		return EImportResult::Failed;
	}

	const FString FileName = FPaths::GetCleanFilename(Path);
	if (!IsModelFile(Path)) {
		SetMessage(FString::Printf(TEXT("%s is not a .gltf or .glb file"), *FileName), true);
		return EImportResult::Failed;
	}

	// Read the model's file list once; the hash and the copy both use it
	bool bFilesOutsideFolder = false;
	const TArray<FString> ReferencedFiles = GetReferencedFiles(Path, bFilesOutsideFolder);

	// The same model imported again: reuse its type instead of adding a copy
	const FMD5Hash Hash = HashModel(Path, ReferencedFiles);
	const int32 ExistingTypeIndex = FindModelByHash(Hash);
	if (ExistingTypeIndex != INDEX_NONE) {
		SetMessage(FString::Printf(TEXT("%s is already imported as %s"), *FileName, *Layout->GetObjectTypes()[ExistingTypeIndex].Name), false);
		OutTypeIndex = ExistingTypeIndex;
		return EImportResult::AlreadyImported;
	}

	// Load from the original first, so nothing is copied if the file can't be loaded
	FString Error;
	UStaticMesh* Mesh = LoadMesh(Path, Error);
	if (!Mesh) {
		SetMessage(Error, true);
		return EImportResult::Failed;
	}

	const FString CacheRoot = GetCacheRoot();
	const FString TypeName = MakeUniqueName(*Layout, CacheRoot, MakeTypeName(FPaths::GetBaseFilename(Path)));
	const int32 TypeIndex = Layout->AddObjectType(TypeName, Mesh, FVector::OneVector, /*bSolidUnderneath*/ false);

	FCachedModel& Cached = CachedModels.Add(TypeIndex);
	Cached.Hash = Hash;
	Cached.Folder = CacheRoot / TypeName;

	bool bMissingFiles = bFilesOutsideFolder;
	bool bCached = CopyToCache(Path, ReferencedFiles, Cached.Folder, bMissingFiles);

	// A model whose buffer wasn't copied wouldn't load next time; try the copy now rather than find out at the next start
	FString CopyError;
	if (bCached && bMissingFiles && !LoadMesh(Cached.Folder / FileName, CopyError)) {
		bCached = false;
	}

	EImportResult Result = EImportResult::Imported;
	if (!bCached) {
		// If the half-made copy can't be deleted either, keep pointing at it so the "x" button can still clean it up
		if (DeleteCacheFolder(Cached.Folder)) {
			Cached.Folder.Empty();
			SetMessage(FString::Printf(TEXT("Imported %s as %s, but couldn't save a copy: it won't be there next time"), *FileName, *TypeName), true);
		} else {
			SetMessage(FString::Printf(TEXT("Imported %s as %s, but couldn't save a working copy, and a partial copy is left in %s (remove it with x)"), *FileName, *TypeName, *Cached.Folder), true);
		}
		Result = EImportResult::ImportedWithWarning;
	} else {
		Cached.bComplete = true;
		// The import-time hash: re-hashing an incomplete copy at startup would give a different one
		SaveCachedHash(Cached.Folder, Hash);
		SaveImportTime(Cached.Folder);

		if (bMissingFiles) {
			SetMessage(FString::Printf(TEXT("Imported %s as %s, but some files it uses are missing or outside its folder: it may look different next time"), *FileName, *TypeName), true);
			Result = EImportResult::ImportedWithWarning;
		} else {
			SetMessage(FString::Printf(TEXT("Imported %s as %s"), *FileName, *TypeName), false);
		}
	}

	OutTypeIndex = TypeIndex;
	return Result;
}

void UModelImportSubsystem::ImportModels(const TArray<FString>& Paths) {
	// One file: its own message says it all
	if (Paths.Num() == 1) {
		ImportModel(Paths[0]);
		return;
	}

	int32 Imported = 0;
	TArray<FString> AlreadyImported, WithWarnings, Failed;
	for (const FString& Path : Paths) {
		const FString FileName = FPaths::GetCleanFilename(Path);
		switch (ImportModel(Path)) {
			case EImportResult::Imported:			++Imported; break;
			case EImportResult::AlreadyImported:	AlreadyImported.Add(FileName); break;
			case EImportResult::ImportedWithWarning:	WithWarnings.Add(FileName); break;
			case EImportResult::Failed:				Failed.Add(FileName); break;
		}
	}

	// e.g. "Imported 2; already imported: a.glb; not fully saved (see log): b.gltf; failed: c.glb"
	FString Message = FString::Printf(TEXT("Imported %d"), Imported);
	if (!AlreadyImported.IsEmpty()) {
		Message += TEXT("; already imported: ") + FString::Join(AlreadyImported, TEXT(", "));
	}
	if (!WithWarnings.IsEmpty()) {
		Message += TEXT("; not fully saved (see log): ") + FString::Join(WithWarnings, TEXT(", "));
	}
	if (!Failed.IsEmpty()) {
		Message += TEXT("; failed: ") + FString::Join(Failed, TEXT(", "));
	}
	SetMessage(Message, !WithWarnings.IsEmpty() || !Failed.IsEmpty());
}

void UModelImportSubsystem::RemoveModel(int32 TypeIndex) {
	ULayoutEditorSystem* Layout = GetLayout();
	const FCachedModel* Cached = CachedModels.Find(TypeIndex);
	if (!Layout || !Cached) {
		return;
	}

	const FString TypeName = Layout->GetObjectTypes()[TypeIndex].Name;
	const FString Folder = Cached->Folder;

	// Delete the copy first: if that fails nothing is removed, so the palette and the cache still agree
	if (!Folder.IsEmpty() && !DeleteCacheFolder(Folder)) {
		SetMessage(FString::Printf(TEXT("Couldn't remove %s: couldn't move %s out of the cache (a file in it may be in use). Try again later"), *TypeName, *Folder), true);
		return;
	}

	CachedModels.Remove(TypeIndex);
	Layout->RemoveObjectType(TypeIndex);
	SetMessage(FString::Printf(TEXT("Removed %s"), *TypeName), false);
}

void UModelImportSubsystem::BeginLoadCachedModels() {
	if (!GetLayout()) {
		return;
	}

	IFileManager& FileManager = IFileManager::Get();
	const FString CacheRoot = GetCacheRoot();

	// Removed models whose folder couldn't be deleted last time (see DeleteCacheFolder)
	FileManager.DeleteDirectory(*(CacheRoot + TEXT("_Removed")), false, true);

	// Oldest import first, so the palette is in the order the models were imported
	TArray<FString> FolderNames;
	FileManager.FindFiles(FolderNames, *(CacheRoot / TEXT("*")), false, true);
	TArray<TPair<int64, FString>> Folders;
	for (const FString& FolderName : FolderNames) {
		Folders.Emplace(LoadImportTime(CacheRoot / FolderName), FolderName);
	}
	Folders.Sort([](const TPair<int64, FString>& A, const TPair<int64, FString>& B) {
		return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value;
	});

	PendingFolders.Reset();
	for (const TPair<int64, FString>& Entry : Folders) {
		PendingFolders.Add(Entry.Value);
	}
	PendingTotal = PendingFolders.Num();
	BrokenModels.Reset();
	SkippedModels.Reset();

	if (PendingFolders.IsEmpty()) {
		return;
	}

	// One model per frame: loading a model builds its collision, which takes long for large ones. FTSTicker keeps going
	// while the game is paused, like the layout editor.
	LoadTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float) {
		if (LoadNextCachedModel()) {
			return true;
		}
		LoadTickerHandle.Reset();
		return false;
	}));
}

bool UModelImportSubsystem::LoadNextCachedModel() {
	ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout || PendingFolders.IsEmpty()) {
		FinishLoadCachedModels();
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();
	const FString CacheRoot = GetCacheRoot();
	const FString BrokenRoot = CacheRoot + TEXT("_Broken");

	const FString TypeName = PendingFolders[0];
	PendingFolders.RemoveAt(0);
	const FString Folder = CacheRoot / TypeName;
	if (!FileManager.DirectoryExists(*Folder)) {
		// Removed or moved since the list was made
		if (PendingFolders.IsEmpty()) {
			FinishLoadCachedModels();
			return false;
		}
		return true;
	}
	SetMessage(FString::Printf(TEXT("Loading saved models %d/%d: %s"), PendingTotal - PendingFolders.Num(), PendingTotal, *TypeName), false);

	// A folder name that isn't a clean type name (made by hand), or that another type already has (e.g. a built-in
	// type added later): left alone and reported, so the user can rename the folder
	if (MakeTypeName(TypeName) != TypeName || Layout->FindObjectType(TypeName) != INDEX_NONE) {
		SkippedModels.Add(FString::Printf(TEXT("%s (name not usable or already taken; rename its folder)"), *TypeName));
	} else {
		const FString ModelFile = FindModelFile(Folder);
		const FString ModelPath = ModelFile.IsEmpty() ? FString() : Folder / ModelFile;

		// Locked right now (antivirus, a sync tool, another copy of the app still writing it): try again next start.
		// Only the model file is checked; a locked buffer or texture fails the load below, and the folder is then
		// usually left in place too because a folder with an open file in it can't be moved.
		if (!ModelFile.IsEmpty() && !CanReadFile(ModelPath)) {
			SkippedModels.Add(FString::Printf(TEXT("%s (in use)"), *TypeName));
		} else {
			FString Error = TEXT("no .gltf or .glb in it");
			UStaticMesh* Mesh = ModelFile.IsEmpty() ? nullptr : LoadMesh(ModelPath, Error);
			if (!Mesh) {
				// Readable but not a loadable model: moved aside rather than deleted (the user's file stays), so it neither
				// fails again every start nor blocks the name
				FString BrokenName = TypeName;
				for (int32 Suffix = 2; FileManager.DirectoryExists(*(BrokenRoot / BrokenName)); ++Suffix) {
					BrokenName = FString::Printf(TEXT("%s (%d)"), *TypeName, Suffix);
				}
				if (MoveFolder(Folder, BrokenRoot / BrokenName)) {
					UE_LOG(LogModelImport, Warning, TEXT("Couldn't load the saved model %s (%s), moved it to %s"), *TypeName, *Error, *(BrokenRoot / BrokenName));
					BrokenModels.Add(TypeName);
				} else {
					UE_LOG(LogModelImport, Warning, TEXT("Couldn't load the saved model %s (%s), and couldn't move it aside"), *TypeName, *Error);
					SkippedModels.Add(FString::Printf(TEXT("%s (%s)"), *TypeName, *Error));
				}
			} else {
				const int32 TypeIndex = Layout->AddObjectType(TypeName, Mesh, FVector::OneVector, /*bSolidUnderneath*/ false);
				FCachedModel& Cached = CachedModels.Add(TypeIndex);
				Cached.Folder = Folder;
				Cached.bComplete = true;
				Cached.Hash = LoadCachedHash(Folder, ModelPath);
			}
		}
	}

	if (PendingFolders.IsEmpty()) {
		FinishLoadCachedModels();
		return false;
	}
	return true;
}

void UModelImportSubsystem::FinishLoadCachedModels() {
	const FString CacheRoot = GetCacheRoot();
	const FString BrokenRoot = CacheRoot + TEXT("_Broken");

	if (!CachedModels.IsEmpty()) {
		UE_LOG(LogModelImport, Log, TEXT("Loaded %d imported models from %s"), CachedModels.Num(), *CacheRoot);
	}

	// Shown in the panel, not only the log, since models the user expects are missing or named differently
	TArray<FString> Lines;
	if (!BrokenModels.IsEmpty()) {
		Lines.Add(FString::Printf(TEXT("Couldn't load saved models, moved to %s (move a folder back into %s to try again): %s"),
			*BrokenRoot, *CacheRoot, *FString::Join(BrokenModels, TEXT(", "))));
	}
	if (!SkippedModels.IsEmpty()) {
		Lines.Add(FString::Printf(TEXT("Saved models not loaded this time: %s"), *FString::Join(SkippedModels, TEXT(", "))));
	}
	if (!Lines.IsEmpty()) {
		SetMessage(FString::Join(Lines, TEXT("\n")), true);
	} else if (PendingTotal > 0) {
		// Replaces the "Loading saved models n/N" progress
		SetMessage(FString::Printf(TEXT("Loaded %d saved models"), PendingTotal), false);
	}

	PendingFolders.Reset();
	PendingTotal = 0;
	BrokenModels.Reset();
	SkippedModels.Reset();
}

void UModelImportSubsystem::FlushPendingLoads() {
	if (PendingFolders.IsEmpty()) {
		return;
	}
	StopLoadTicker();
	while (LoadNextCachedModel()) {}
}

void UModelImportSubsystem::StopLoadTicker() {
	if (LoadTickerHandle.IsValid()) {
		FTSTicker::GetCoreTicker().RemoveTicker(LoadTickerHandle);
		LoadTickerHandle.Reset();
	}
}

ULayoutEditorSystem* UModelImportSubsystem::GetLayout() const {
	return UWorld::GetSubsystem<ULayoutEditorSystem>(GetWorld());
}

bool UModelImportSubsystem::CopyToCache(const FString& Path, const TArray<FString>& ReferencedFiles, const FString& Folder, bool& bOutMissingFiles) {
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.MakeDirectory(*Folder, true)
		|| FileManager.Copy(*(Folder / FPaths::GetCleanFilename(Path)), *Path) != COPY_OK) {
		return false;
	}

	// Buffers and textures kept in separate files next to the model, copied with their relative paths
	const FString SourceFolder = FPaths::GetPath(Path);
	for (const FString& RelativePath : ReferencedFiles) {
		// ResolveReferencedFile already refuses paths that leave the folder; this is the last line of defence before writing
		const FString Destination = FPaths::ConvertRelativePathToFull(Folder / RelativePath);
		if (!FPaths::IsUnderDirectory(Destination, Folder)) {
			bOutMissingFiles = true;
			continue;
		}

		FileManager.MakeDirectory(*FPaths::GetPath(Destination), true);
		if (FileManager.Copy(*Destination, *(SourceFolder / RelativePath)) != COPY_OK) {
			bOutMissingFiles = true;
		}
	}
	return true;
}

bool UModelImportSubsystem::DeleteCacheFolder(const FString& Folder) {
	// Only a folder directly inside the cache: never the cache itself, which holds every model
	const FString FullFolder = FPaths::ConvertRelativePathToFull(Folder);
	const FString FolderName = FPaths::GetCleanFilename(FullFolder);
	if (FPaths::GetPath(FullFolder) != GetCacheRoot() || FolderName.IsEmpty() || FolderName == TEXT(".") || FolderName == TEXT("..")) {
		UE_LOG(LogModelImport, Error, TEXT("Refused to delete %s: not a model folder in the cache"), *FullFolder);
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.DirectoryExists(*FullFolder)) {
		return true;
	}

	// Renamed out of the cache first, which either fully happens or not at all. Deleting a folder file by file can stop
	// half way (a locked file) and leave a half model that fails to load next time. If the delete after the rename
	// doesn't finish, the rest is cleared at the next start.
	const FString RemovedRoot = GetCacheRoot() + TEXT("_Removed");
	// GUID only: the folder name in it as well could push a long name past Windows' path limits
	const FString Tombstone = RemovedRoot / FGuid::NewGuid().ToString();
	if (!MoveFolder(FullFolder, Tombstone)) {
		return false;
	}
	FileManager.DeleteDirectory(*Tombstone, false, true);
	return true;
}

FMD5Hash UModelImportSubsystem::HashModel(const FString& Path, const TArray<FString>& ReferencedFiles) {
	FMD5 Md5;
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(1024 * 1024);

	// Read in 1 MB pieces, so large models (even over 2 GB) don't have to fit in memory at once
	auto AddFile = [&Md5, &Buffer](const FString& File) {
		const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*File, FILEREAD_Silent));
		if (!Reader) {
			return false;
		}
		for (int64 Remaining = Reader->TotalSize(); Remaining > 0 && !Reader->IsError();) {
			const int64 Size = FMath::Min<int64>(Remaining, Buffer.Num());
			Reader->Serialize(Buffer.GetData(), Size);
			Md5.Update(Buffer.GetData(), Size);
			Remaining -= Size;
		}
		return !Reader->IsError();
	};

	if (!AddFile(Path)) {
		return FMD5Hash();
	}
	// A re-export that only changed a texture or buffer is a different model
	for (const FString& RelativePath : ReferencedFiles) {
		AddFile(FPaths::GetPath(Path) / RelativePath);
	}

	FMD5Hash Hash;
	Hash.Set(Md5);
	return Hash;
}

FMD5Hash UModelImportSubsystem::LoadCachedHash(const FString& Folder, const FString& ModelPath) {
	// A damaged or edited file is re-hashed below
	FString HashText;
	FMD5Hash Hash;
	if (FFileHelper::LoadFileToString(HashText, *(Folder / HashFileName))) {
		HashFromString(HashText, Hash);
	}

	// Cached before hashes were saved, or the file was lost: hash the copy and save it for next time
	if (!Hash.IsValid()) {
		bool bSkipped = false;
		Hash = HashModel(ModelPath, GetReferencedFiles(ModelPath, bSkipped));
		SaveCachedHash(Folder, Hash);
	}
	return Hash;
}

void UModelImportSubsystem::SaveCachedHash(const FString& Folder, const FMD5Hash& Hash) {
	if (Hash.IsValid()) {
		FFileHelper::SaveStringToFile(LexToString(Hash), *(Folder / HashFileName));
	}
}

int64 UModelImportSubsystem::LoadImportTime(const FString& Folder) {
	FString Text;
	if (FFileHelper::LoadFileToString(Text, *(Folder / ImportTimeFileName)) && Text.TrimStartAndEnd().IsNumeric()) {
		return FCString::Atoi64(*Text);
	}
	// Cached before import times were saved, or the file was lost
	return IFileManager::Get().GetStatData(*Folder).CreationTime.GetTicks();
}

void UModelImportSubsystem::SaveImportTime(const FString& Folder) {
	FFileHelper::SaveStringToFile(LexToString(FDateTime::UtcNow().GetTicks()), *(Folder / ImportTimeFileName));
}

FString UModelImportSubsystem::MakeTypeName(const FString& BaseName) {
	FString Name = BaseName;
	// ImGui hides everything after "##" in a label
	while (Name.ReplaceInline(TEXT("##"), TEXT("#")) > 0) {}
	// Windows drops trailing dots and spaces from folder names, so the name wouldn't match its folder next time
	Name.TrimStartAndEndInline();
	while (Name.EndsWith(TEXT(".")) || Name.EndsWith(TEXT(" "))) {
		Name.LeftChopInline(1);
	}
	// e.g. a file called ".glb"
	if (Name.IsEmpty()) {
		return TEXT("Model");
	}

	// Device names Windows doesn't allow as folder names
	static const TCHAR* const ReservedNames[] = {
		TEXT("CON"), TEXT("PRN"), TEXT("AUX"), TEXT("NUL"),
		TEXT("COM1"), TEXT("COM2"), TEXT("COM3"), TEXT("COM4"), TEXT("COM5"), TEXT("COM6"), TEXT("COM7"), TEXT("COM8"), TEXT("COM9"),
		TEXT("LPT1"), TEXT("LPT2"), TEXT("LPT3"), TEXT("LPT4"), TEXT("LPT5"), TEXT("LPT6"), TEXT("LPT7"), TEXT("LPT8"), TEXT("LPT9"),
	};
	FString Stem, Extension;
	Name.Split(TEXT("."), &Stem, &Extension);	// "CON.old" is reserved too
	const FString& Device = Stem.IsEmpty() ? Name : Stem;
	for (const TCHAR* Reserved : ReservedNames) {
		if (Device.Equals(Reserved, ESearchCase::IgnoreCase)) {
			return Name + TEXT(" model");
		}
	}
	return Name;
}

FString UModelImportSubsystem::GetCacheRoot() {
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ImportedModels"));
}

bool UModelImportSubsystem::HashFromString(const FString& Text, FMD5Hash& OutHash) {
	const FString Trimmed = Text.TrimStartAndEnd();
	if (Trimmed.Len() != 32) {
		return false;
	}
	for (const TCHAR Char : Trimmed) {
		if (!CheckTCharIsHex(Char)) {
			return false;
		}
	}
	LexFromString(OutHash, *Trimmed);
	return true;
}

int32 UModelImportSubsystem::FindModelByHash(const FMD5Hash& Hash) const {
	if (Hash.IsValid()) {
		for (const TPair<int32, FCachedModel>& Cached : CachedModels) {
			if (Cached.Value.Hash == Hash) {
				return Cached.Key;
			}
		}
	}
	return INDEX_NONE;
}

FMD5Hash UModelImportSubsystem::GetModelHash(int32 TypeIndex) const {
	const FCachedModel* Cached = CachedModels.Find(TypeIndex);
	return Cached ? Cached->Hash : FMD5Hash();
}

FString UModelImportSubsystem::GetModelFolder(int32 TypeIndex) const {
	const FCachedModel* Cached = CachedModels.Find(TypeIndex);
	return Cached && Cached->bComplete ? Cached->Folder : FString();
}

FString UModelImportSubsystem::FindModelFile(const FString& Folder) {
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Folder / TEXT("*")), true, false);
	Files.Sort();
	const FString* ModelFile = Files.FindByPredicate(&UModelImportSubsystem::IsModelFile);
	return ModelFile ? *ModelFile : FString();
}

bool UModelImportSubsystem::IsModelFile(const FString& Path) {
	const FString Extension = FPaths::GetExtension(Path);
	return Extension.Equals(TEXT("gltf"), ESearchCase::IgnoreCase) || Extension.Equals(TEXT("glb"), ESearchCase::IgnoreCase);
}

void UModelImportSubsystem::SetMessage(const FString& Message, bool bIsError) {
	LastMessage = Message;
	bLastMessageIsError = bIsError;
	if (bIsError) {
		UE_LOG(LogModelImport, Warning, TEXT("%s"), *Message);
	} else {
		UE_LOG(LogModelImport, Log, TEXT("%s"), *Message);
	}
}
