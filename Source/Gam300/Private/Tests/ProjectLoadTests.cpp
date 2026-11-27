// Tests of UProjectSystem's record of a project layout that couldn't be loaded: saves refuse to write over it
// (CanWriteLayoutFile), until it's saved over on purpose or loads after all.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ProjectSystem.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectsUnreadableLayout, "CrowdCrush.Projects.UnreadableLayout", CC_TEST_FLAGS)
bool FCrowdCrushProjectsUnreadableLayout::RunTest(const FString& Parameters) {
	// A game instance subsystem must be made inside a game instance; this one isn't initialised (no level opens, no list is read)
	UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
	UProjectSystem* Projects = NewObject<UProjectSystem>(GameInstance);
	const FString File = TEXT("C:/Projects/Station/Layout.json");
	const FString Reason = TEXT("Layout.json was saved by a newer version of the editor");

	FLayoutLoadResult Result;
	TestFalse(TEXT("Nothing to report before a load"), Projects->TakeLayoutLoadResult(Result));
	TestFalse(TEXT("No file is unreadable before a load"), Projects->IsUnreadableLayoutFile(File));

	Projects->NoteLayoutLoaded(File, false, Reason);
	TestTrue(TEXT("The file that failed to load is unreadable"), Projects->IsUnreadableLayoutFile(File));
	TestTrue(TEXT("... however its path is written"), Projects->IsUnreadableLayoutFile(TEXT("c:\\projects\\station\\LAYOUT.json")));
	TestFalse(TEXT("Another file isn't"), Projects->IsUnreadableLayoutFile(TEXT("C:/Projects/Other/Layout.json")));
	TestFalse(TEXT("Nor an empty path"), Projects->IsUnreadableLayoutFile(FString()));
	TestEqual(TEXT("The reason is kept for the refusal message"), Projects->GetUnreadableLayoutReason(), Reason);

	TestTrue(TEXT("The failure is reported"), Projects->TakeLayoutLoadResult(Result));
	TestTrue(TEXT("... as a failure"), Result.bFailed);
	TestEqual(TEXT("... with its reason"), Result.Message, Reason);
	TestFalse(TEXT("... only once"), Projects->TakeLayoutLoadResult(Result));
	TestTrue(TEXT("Taking the result doesn't make the file safe to save over"), Projects->IsUnreadableLayoutFile(File));

	Projects->NoteLayoutFileWritten(TEXT("C:/Projects/Other/Layout.json"));
	TestTrue(TEXT("Writing another file leaves it guarded"), Projects->IsUnreadableLayoutFile(File));
	Projects->NoteLayoutFileWritten(File);
	TestFalse(TEXT("Saved over on purpose, it's an ordinary file again"), Projects->IsUnreadableLayoutFile(File));
	TestTrue(TEXT("... with no reason left"), Projects->GetUnreadableLayoutReason().IsEmpty());

	// Unreadable, then loaded after all (e.g. opened again with a newer build)
	Projects->NoteLayoutLoaded(File, false, Reason);
	Projects->NoteLayoutLoaded(File, true, TEXT("Loaded 9 objects from Layout.json"));
	TestFalse(TEXT("A file that loads isn't unreadable"), Projects->IsUnreadableLayoutFile(File));
	TestTrue(TEXT("The latest load is reported"), Projects->TakeLayoutLoadResult(Result));
	TestFalse(TEXT("... as a success"), Result.bFailed);

	// Another file loading fine doesn't clear the unreadable one
	Projects->NoteLayoutLoaded(File, false, Reason);
	Projects->NoteLayoutLoaded(TEXT("C:/Projects/Other/Layout.json"), true, TEXT("Loaded"));
	TestTrue(TEXT("Another file's load leaves the unreadable one guarded"), Projects->IsUnreadableLayoutFile(File));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectsUnreadableLayoutGuard, "CrowdCrush.Projects.UnreadableLayoutGuard", CC_TEST_FLAGS)
bool FCrowdCrushProjectsUnreadableLayoutGuard::RunTest(const FString& Parameters) {
	UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
	UProjectSystem* Projects = NewObject<UProjectSystem>(GameInstance);
	const FString Folder = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushTest_") + FGuid::NewGuid().ToString());
	const FString File = Folder / TEXT("Layout.json");
	const FString Other = Folder / TEXT("Other.json");
	FFileHelper::SaveStringToFile(TEXT("{}"), *File);
	FString Message;

	TestTrue(TEXT("An ordinary file may be written"), Projects->CanWriteLayoutFile(File, false, Message));
	Projects->NoteLayoutLoaded(File, false, TEXT("saved by a newer version"));
	TestFalse(TEXT("Not over the layout that couldn't be loaded"), Projects->CanWriteLayoutFile(File, false, Message));
	TestTrue(TEXT("... saying why"), Message.Contains(TEXT("saved by a newer version")));
	TestTrue(TEXT("... unless told to replace it"), Projects->CanWriteLayoutFile(File, true, Message));
	TestTrue(TEXT("Another file may be written"), Projects->CanWriteLayoutFile(Other, false, Message));

	IFileManager::Get().Delete(*File);
	TestTrue(TEXT("Moved away, there's nothing to replace"), Projects->CanWriteLayoutFile(File, false, Message));
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

#endif
