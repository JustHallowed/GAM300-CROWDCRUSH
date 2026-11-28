// Tests of the layout backups (FLayoutSaveLoad::FindBackups): each save keeps the previous save, with its models and
// floorplan folder, outside the layout folders, the last few of them; the layout is written through a temporary file,
// and one left alone by an interrupted save is put back.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolderUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutBackup, "CrowdCrush.Layout.SaveLoad.Backup", CC_TEST_FLAGS)
bool FCrowdCrushLayoutBackup::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempLayoutFiles Files;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	const FString Name = Files.Reserve(TEXT("Backed"));
	const FString FilePath = FLayoutSaveLoad::GetLayoutFilePath(Name);
	const FVector FirstLocation(100, 200, 150);
	const FVector SecondLocation(-300, 50, 150);

	AActor* Wall = Layout->SpawnObjectAt(Layout->FindObjectType(TEXT("Wall")), FTransform(FirstLocation));
	if (!TestNotNull(TEXT("A wall is placed"), Wall)) return false;
	FString Message;
	if (!TestTrue(TEXT("First save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	TestEqual(TEXT("Nothing to back up the first time"), FLayoutSaveLoad::FindBackups(FilePath).Num(), 0);

	// What an earlier save left next to the file: an imported model and a floorplan picture
	const FString ModelFile = FLayoutSaveLoad::GetModelDirectoryForFile(FilePath) / TEXT("Kiosk/Kiosk.glb");
	const FString PictureFile = FLayoutSaveLoad::GetReferenceDirectoryForFile(FilePath) / TEXT("plan.png");
	FFileHelper::SaveStringToFile(TEXT("model"), *ModelFile);
	FFileHelper::SaveStringToFile(TEXT("picture"), *PictureFile);

	Wall->SetActorLocation(SecondLocation);
	if (!TestTrue(TEXT("Second save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;

	const TArray<FString> Backups = FLayoutSaveLoad::FindBackups(FilePath);
	if (!TestEqual(TEXT("The previous save is backed up"), Backups.Num(), 1)) return false;
	const FString BackupFile = Backups[0];
	TestTrue(TEXT("... with its models"), FPaths::FileExists(FLayoutSaveLoad::GetModelDirectoryForFile(BackupFile) / TEXT("Kiosk/Kiosk.glb")));
	TestTrue(TEXT("... and its floorplan folder"), FPaths::FileExists(FLayoutSaveLoad::GetReferenceDirectoryForFile(BackupFile) / TEXT("plan.png")));
	TestFalse(TEXT("No temporary file is left next to the layout"), FPaths::FileExists(FilePath + TEXT(".tmp")));
	TestFalse(TEXT("The backup isn't in the layout folder"), FPaths::IsUnderDirectory(BackupFile, FLayoutSaveLoad::GetLayoutDirectory()));
	TestEqual(TEXT("... so only the layout is listed in its folder, not its backup"),
		FLayoutSaveLoad::FindSavedLayouts({ FLayoutSaveLoad::GetLayoutDirectory() }), TArray<FString>{ Name });
	TestFalse(TEXT("Another file has its own backups"), FolderUtils::IsSamePath(FLayoutSaveLoad::GetBackupDirectoryForFile(FilePath),
		FLayoutSaveLoad::GetBackupDirectoryForFile(FLayoutSaveLoad::GetLayoutFilePath(TEXT("Other")))));
	TestTrue(TEXT("A named layout's backups are under Stations, by its name"), FolderUtils::IsSamePath(
		FLayoutSaveLoad::GetBackupDirectoryForFile(FilePath), FLayoutSaveLoad::GetBackupDirectory() / TEXT("Stations") / Name));
	FString SourceFile;
	FFileHelper::LoadFileToString(SourceFile, *(FPaths::GetPath(BackupFile) / TEXT("From.txt")));
	TestTrue(TEXT("From.txt says which file it's a backup of"), FolderUtils::IsSamePath(SourceFile, FilePath));

	// The backup is the first save: loading it puts the wall back where it was then
	if (!TestTrue(TEXT("The backup loads"), FLayoutSaveLoad::LoadFromFile(*Layout, BackupFile, Message))) return false;
	if (TestEqual(TEXT("One object in the backup"), Layout->GetPlacedObjectCount(), 1)) {
		const TArray<AActor*> Placed = Layout->GetPlacedActors();
		TestTrue(TEXT("Where it was at the first save"), Placed[0]->GetActorLocation().Equals(FirstLocation, 0.1));
	}

	// The layout file itself is the second save
	if (!TestTrue(TEXT("The layout loads"), FLayoutSaveLoad::LoadFromFile(*Layout, FilePath, Message))) return false;
	if (TestEqual(TEXT("One object in the layout"), Layout->GetPlacedObjectCount(), 1)) {
		const TArray<AActor*> Placed = Layout->GetPlacedActors();
		TestTrue(TEXT("Where it was at the second save"), Placed[0]->GetActorLocation().Equals(SecondLocation, 0.1));
	}

	// Each save keeps one more, up to the last few: an older one isn't replaced by the next save (e.g. after a Revert)
	for (int32 SaveIndex = 0; SaveIndex < FLayoutSaveLoad::BackupsKeptPerFile + 1; ++SaveIndex) {
		FLayoutSaveLoad::Save(*Layout, Name, Message);
	}
	const TArray<FString> KeptBackups = FLayoutSaveLoad::FindBackups(FilePath);
	TestEqual(TEXT("Only the last few saves are kept"), KeptBackups.Num(), FLayoutSaveLoad::BackupsKeptPerFile);
	TestFalse(TEXT("... the oldest pruned"), KeptBackups.Contains(BackupFile));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutBackupWithModels, "CrowdCrush.Layout.SaveLoad.BackupWithModels", CC_TEST_FLAGS)
bool FCrowdCrushLayoutBackupWithModels::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString FilePath = FLayoutSaveLoad::GetLayoutFilePath(Files.Reserve(TEXT("Reverted")));
	TestFalse(TEXT("Nothing to back up without a file"), FLayoutSaveLoad::BackUpLayoutFile(FilePath));

	// Revert backs up the user's copy before deleting it: the models are copied, as the layout is still there then
	const FString ModelFile = FLayoutSaveLoad::GetModelDirectoryForFile(FilePath) / TEXT("Kiosk/Kiosk.glb");
	FFileHelper::SaveStringToFile(TEXT("{}"), *FilePath);
	FFileHelper::SaveStringToFile(TEXT("model"), *ModelFile);
	if (!TestTrue(TEXT("Backed up"), FLayoutSaveLoad::BackUpLayoutFile(FilePath))) return false;

	const TArray<FString> Backups = FLayoutSaveLoad::FindBackups(FilePath);
	if (!TestEqual(TEXT("One backup"), Backups.Num(), 1)) return false;
	TestTrue(TEXT("... with the models"), FPaths::FileExists(FLayoutSaveLoad::GetModelDirectoryForFile(Backups[0]) / TEXT("Kiosk/Kiosk.glb")));
	TestTrue(TEXT("... which are still next to the layout"), FPaths::FileExists(ModelFile));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutInterruptedSave, "CrowdCrush.Layout.SaveLoad.InterruptedSave", CC_TEST_FLAGS)
bool FCrowdCrushLayoutInterruptedSave::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("Interrupted"));
	const FString FilePath = FLayoutSaveLoad::GetLayoutFilePath(Name);
	TestFalse(TEXT("No file, no .tmp: nothing to recover"), FLayoutSaveLoad::RecoverInterruptedSave(FilePath));

	// A save stopped after deleting the file and before renaming its .tmp (FolderUtils::SaveTextReplacing)
	FFileHelper::SaveStringToFile(TEXT("{}"), *(FilePath + TEXT(".tmp")));
	TestEqual(TEXT("The layout is still listed"), FLayoutSaveLoad::FindSavedLayouts({ FLayoutSaveLoad::GetLayoutDirectory() }), TArray<FString>{ Name });
	TestTrue(TEXT("... and its file is back"), FPaths::FileExists(FilePath));
	TestFalse(TEXT("... in place of the .tmp"), FPaths::FileExists(FilePath + TEXT(".tmp")));
	TestTrue(TEXT("A file that exists needs nothing"), FLayoutSaveLoad::RecoverInterruptedSave(FilePath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutBackupProjects, "CrowdCrush.Layout.SaveLoad.BackupProjects", CC_TEST_FLAGS)
bool FCrowdCrushLayoutBackupProjects::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempLayoutFiles Files;
	// Every project's file is Layout.json: its backups go by the project folder's name
	const FString Root = FPaths::GetPath(FLayoutSaveLoad::GetLayoutDirectory());
	const FString ProjectFile = Root / TEXT("Elsewhere/ABCDMap/Layout.json");
	const FString SameNameFile = Root / TEXT("Other place/ABCDMap/Layout.json");
	TestTrue(TEXT("A project's backups are under Projects, by its folder"), FolderUtils::IsSamePath(
		FLayoutSaveLoad::GetBackupDirectoryForFile(ProjectFile), FLayoutSaveLoad::GetBackupDirectory() / TEXT("Projects/ABCDMap")));

	// Two projects of the same name share the folder, but each keeps its own backups
	FFileHelper::SaveStringToFile(TEXT("{}"), *ProjectFile);
	FFileHelper::SaveStringToFile(TEXT("{}"), *SameNameFile);
	TestTrue(TEXT("Backed up"), FLayoutSaveLoad::BackUpLayoutFile(ProjectFile));
	TestTrue(TEXT("The other backed up"), FLayoutSaveLoad::BackUpLayoutFile(SameNameFile));
	TestEqual(TEXT("One backup of the first"), FLayoutSaveLoad::FindBackups(ProjectFile).Num(), 1);
	TestEqual(TEXT("One backup of the other"), FLayoutSaveLoad::FindBackups(SameNameFile).Num(), 1);
	return true;
}

#endif
