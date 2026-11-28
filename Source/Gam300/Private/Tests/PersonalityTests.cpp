// Editable personalities: the personalities every station shares (UCrowdPersonalityLibrary) and their file, stations
// referring to them by id, undo by id and the replay's recorded personalities.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/IAssetRegistry.h"
#include "CrowdPersonalityFile.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "LayoutObjectState.h"
#include "LayoutReplayTrack.h"
#include "LayoutUndoRedoSystem.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace PersonalityTestUtil {
	/** The asset registry scans in the background in the editor: the library's defaults need it complete */
	void WaitForAssets() {
		IAssetRegistry::GetChecked().WaitForCompletion();
	}

	/** Every spawner in the world has no personality or one of the library's */
	bool AllSpawnersOnLibrary(FAutomationTestBase& Test, UWorld& World, const UCrowdPersonalityLibrary& Library, const TCHAR* When) {
		const TArray<UCrowdPersonalityProfile*> All = Library.GetAll();
		bool bAllOk = true;
		for (TActorIterator<ASpawnerWaypoint> It(&World); It; ++It) {
			const UCrowdPersonalityProfile* Profile = It->personality;
			if (Profile && !All.Contains(Profile)) {
				Test.AddError(FString::Printf(TEXT("%s: a spawner holds a personality not in the library"), When));
				bAllOk = false;
			}
		}
		return bAllOk;
	}
}

namespace PersonalityTestUtil {
	FString RangeJson(float Min, float Max) {
		return FString::Printf(TEXT("{\"Min\":%f,\"Max\":%f}"), Min, Max);
	}

	/** A personality as the shared file has it: its values under Values, here only Pace (the rest keep the class defaults) */
	FString PersonalityJson(const FString& Id, const FString& Name, float PaceMin, float PaceMax, const FString& Source = FString()) {
		return FString::Printf(TEXT("{\"Id\":\"%s\",\"Name\":\"%s\",\"Source\":\"%s\",\"Values\":{\"Pace\":%s}}"),
			*Id, *Name, *Source, *RangeJson(PaceMin, PaceMax));
	}

	/** The shared personality file with these personalities and deletions (each {"Id": ..., "Replacement": ...}) */
	FString SharedFileJson(const TArray<FString>& Personalities, const TArray<FString>& Deleted = {}, int32 Version = 1) {
		return FString::Printf(TEXT("{\"Version\":%d,\"Personalities\":[%s],\"Deleted\":[%s]}"), Version,
			*FString::Join(Personalities, TEXT(",")), *FString::Join(Deleted, TEXT(",")));
	}

	/**
	 * A spawner at (X, 0, 0) referring to a personality as a version 14 station does (its id, name and asset), or by an
	 * asset path only (a version 13 station)
	 */
	FString SpawnerJson(double X, const FString& PersonalityId, const FString& PersonalityName, const FString& AssetPath = FString()) {
		return FString::Printf(TEXT("{\"Type\":\"Spawner\",\"Location\":{\"X\":%f,\"Y\":0,\"Z\":0},\"Rotation\":{\"Pitch\":0,\"Yaw\":0,\"Roll\":0},")
			TEXT("\"Scale\":{\"X\":1,\"Y\":1,\"Z\":1},\"PersonalityId\":\"%s\",\"PersonalityName\":\"%s\",\"Personality\":\"%s\"}"),
			X, *PersonalityId, *PersonalityName, *AssetPath);
	}

	FString StationJson(int32 Version, const TArray<FString>& Objects) {
		return FString::Printf(TEXT("{\"Version\":%d,\"Objects\":[%s]}"), Version, *FString::Join(Objects, TEXT(",")));
	}

	/** The layout's spawner placed at X (objects are found by place, not by their order in the layout) */
	ASpawnerWaypoint* FindSpawnerAt(const ULayoutEditorSystem& Layout, double X) {
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Object.Actor);
			if (Spawner && FMath::IsNearlyEqual(Spawner->GetActorLocation().X, X, 1.0)) {
				return Spawner;
			}
		}
		return nullptr;
	}

	/** A spawner placed at X on Personality, as the layout editor places it */
	ASpawnerWaypoint* PlaceSpawner(ULayoutEditorSystem& Layout, double X, UCrowdPersonalityProfile* Personality) {
		ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout.SpawnObject(Layout.FindObjectType(TEXT("Spawner")), FVector(X, 0, 0)));
		if (Spawner) {
			Spawner->personality = Personality;
		}
		return Spawner;
	}

	FString IdString(const FGuid& Id) {
		return Id.ToString(EGuidFormats::DigitsWithHyphens);
	}
}

namespace PersonalityTestUtil {
	/**
	 * Records two batches of a spawner on personality P, changes P (Change), and runs from 1 s: the resumed agents'
	 * personality profiles
	 */
	TArray<const UCrowdPersonalityProfile*> RunFromHereAfter(FAutomationTestBase& Test, UWorld& World, UCrowdPersonalityProfile*& OutP,
		TFunctionRef<void(UCrowdPersonalityLibrary&, UCrowdPersonalityProfile&)> Change) {
		TArray<const UCrowdPersonalityProfile*> Profiles;
		CrowdCrushTests::FReplayRun Run(World);
		UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(&World);
		if (!Run.Replay || !Run.Layout || !Library) {
			Test.AddError(TEXT("Replay, layout and library exist"));
			return Profiles;
		}
		Run.PlaceExit();
		Run.PlaceSpawner();
		if (!Run.Exit || !Run.Spawner) {
			Test.AddError(TEXT("Exit and spawner placed"));
			return Profiles;
		}
		OutP = Library->Create();
		Library->RenamePersonality(*OutP, TEXT("Recorded name"));
		OutP->DebugColor = FLinearColor(0.f, 1.f, 0.f, 1.f);
		Run.Spawner->personality = OutP;

		Run.SpawnBatch();
		Run.Advance(1.0);
		Run.SpawnBatch();
		Run.Advance(2.0);
		Change(*Library, *OutP);
		Run.Replay->Seek(1.0);
		FString Message;
		Test.TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));

		FMassEntityManager& Entities = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
		for (const FMassEntityHandle Handle : CrowdCrushTests::FindStepAgents(World)) {
			const FCrowdAgentFragment* Crowd = Entities.GetFragmentDataPtr<FCrowdAgentFragment>(Handle);
			if (Crowd) {
				Profiles.Add(Crowd->PersonalityProfile.Get());
			}
		}
		UGameplayStatics::SetGamePaused(&World, false);
		return Profiles;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The shared personalities themselves (UCrowdPersonalityLibrary)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLibraryDefaults, "CrowdCrush.Personalities.Library.Defaults", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLibraryDefaults::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library exists"), Library)) return false;

	const TArray<TObjectPtr<UCrowdPersonalityProfile>> Assets = UCrowdPersonalityProfile::FindAll();
	const TArray<UCrowdPersonalityProfile*> All = Library->GetAll();
	if (!TestTrue(TEXT("Some assets"), Assets.Num() > 0)) return false;
	TestEqual(TEXT("A copy of every asset"), All.Num(), Assets.Num());

	TSet<FGuid> Ids;
	for (const UCrowdPersonalityProfile* Copy : All) {
		TestTrue(TEXT("Valid id"), Copy->Id.IsValid());
		Ids.Add(Copy->Id);
		TestTrue(TEXT("Owned by the library"), Copy->GetOuter() == Library);
		TestEqual(TEXT("Its fixed id, from its asset"), Copy->Id, UCrowdPersonalityLibrary::GetAssetCopyId(Copy->SourceAsset));
		const UCrowdPersonalityProfile* Asset = Cast<UCrowdPersonalityProfile>(Copy->SourceAsset.ResolveObject());
		if (!TestNotNull(TEXT("Source is a loaded asset"), Asset)) continue;
		TestTrue(TEXT("Source is one of the assets"), Assets.Contains(Asset));
		TestEqual(TEXT("Pace.Min"), Copy->Pace.Min, Asset->Pace.Min);
		TestEqual(TEXT("Pace.Max"), Copy->Pace.Max, Asset->Pace.Max);
		TestEqual(TEXT("WalkSpeed.Min"), Copy->WalkSpeed.Min, Asset->WalkSpeed.Min);
		TestEqual(TEXT("WalkSpeed.Max"), Copy->WalkSpeed.Max, Asset->WalkSpeed.Max);
		TestEqual(TEXT("Name"), Copy->GetDisplayName(), Asset->GetDisplayName());
		TestTrue(TEXT("FindCopyOfAsset"), Library->FindCopyOfAsset(FSoftObjectPath(Asset)) == Copy);
	}
	TestEqual(TEXT("Distinct ids"), Ids.Num(), All.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLibraryDuplicate, "CrowdCrush.Personalities.Library.Duplicate", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLibraryDuplicate::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library exists"), Library)) return false;
	if (!TestTrue(TEXT("Has defaults"), Library->GetAll().Num() > 0)) return false;

	UCrowdPersonalityProfile* Source = Library->GetAll()[0];
	Source->Pace = FCrowdFloatRange(0.15f, 0.25f);
	UCrowdPersonalityProfile* Copy = Library->Duplicate(*Source);
	if (!TestNotNull(TEXT("Copy"), Copy)) return false;
	TestEqual(TEXT("Name"), Copy->GetDisplayName(), Source->GetDisplayName() + TEXT(" copy"));
	TestTrue(TEXT("New id"), Copy->Id.IsValid() && Copy->Id != Source->Id);
	TestEqual(TEXT("Its values (every one: Contracts.ValuesKnown)"), Copy->Pace.Min, 0.15f);
	TestEqual(TEXT("Same source"), Copy->SourceAsset, Source->SourceAsset);

	UCrowdPersonalityProfile* Again = Library->Duplicate(*Source);
	if (!TestNotNull(TEXT("Second copy"), Again)) return false;
	TestEqual(TEXT("Second copy name"), Again->GetDisplayName(), Source->GetDisplayName() + TEXT(" copy 2"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLibraryRename, "CrowdCrush.Personalities.Library.Rename", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLibraryRename::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library exists"), Library)) return false;
	UCrowdPersonalityProfile* A = Library->Create();
	UCrowdPersonalityProfile* B = Library->Create();
	if (!TestNotNull(TEXT("A"), A) || !TestNotNull(TEXT("B"), B)) return false;
	const FGuid IdBefore = A->Id;

	TestFalse(TEXT("Another's name in other case"), Library->RenamePersonality(*A, B->GetDisplayName().ToUpper()));
	TestFalse(TEXT("Empty"), Library->RenamePersonality(*A, TEXT("")));
	TestFalse(TEXT("Only spaces"), Library->RenamePersonality(*A, TEXT("   ")));
	TestTrue(TEXT("Free name"), Library->RenamePersonality(*A, TEXT("Office worker")));
	TestEqual(TEXT("Renamed"), A->GetDisplayName(), FString(TEXT("Office worker")));
	TestEqual(TEXT("Id kept"), A->Id, IdBefore);
	TestTrue(TEXT("Found by name, any case and spaces"), Library->FindByName(TEXT(" office WORKER ")) == A);
	TestTrue(TEXT("Found by id"), Library->FindById(IdBefore) == A);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLibraryDelete, "CrowdCrush.Personalities.Library.Delete", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLibraryDelete::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(&World);
	if (!TestNotNull(TEXT("Library exists"), Library)) return false;
	UCrowdPersonalityProfile* A = Library->Create();
	UCrowdPersonalityProfile* B = Library->Create();
	ASpawnerWaypoint* First = World.SpawnActor<ASpawnerWaypoint>(FVector(0, 0, 0), FRotator::ZeroRotator);
	ASpawnerWaypoint* Second = World.SpawnActor<ASpawnerWaypoint>(FVector(500, 0, 0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Spawners"), First) || !TestNotNull(TEXT("Second spawner"), Second)) return false;
	First->personality = A;
	Second->personality = A;
	TestEqual(TEXT("Two users"), Library->FindUsers(*A).Num(), 2);

	TestEqual(TEXT("Delete A, give them B"), Library->Delete(*A, B), 2);
	TestTrue(TEXT("First on B"), First->personality == B);
	TestTrue(TEXT("Second on B"), Second->personality == B);
	TestFalse(TEXT("A gone"), Library->GetAll().Contains(A));
	PersonalityTestUtil::AllSpawnersOnLibrary(*this, World, *Library, TEXT("After Delete"));

	TestEqual(TEXT("Delete B, give them none"), Library->Delete(*B, nullptr), 2);
	TestNull(TEXT("First none"), First->personality.Get());
	TestNull(TEXT("Second none"), Second->personality.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLibraryReset, "CrowdCrush.Personalities.Library.ResetToSource", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLibraryReset::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library exists"), Library)) return false;
	if (!TestTrue(TEXT("Has defaults"), Library->GetAll().Num() > 0)) return false;

	UCrowdPersonalityProfile* Copy = Library->GetAll()[0];
	const UCrowdPersonalityProfile* Asset = Cast<UCrowdPersonalityProfile>(Copy->SourceAsset.TryLoad());
	if (!TestNotNull(TEXT("Source asset"), Asset)) return false;
	const FGuid Id = Copy->Id;
	Copy->Pace = FCrowdFloatRange(0.9f, 1.f);
	TestTrue(TEXT("Rename"), Library->RenamePersonality(*Copy, TEXT("Changed")));

	TestTrue(TEXT("Reset"), Library->ResetToSource(*Copy));
	TestEqual(TEXT("Pace.Min back"), Copy->Pace.Min, Asset->Pace.Min);
	TestEqual(TEXT("Pace.Max back"), Copy->Pace.Max, Asset->Pace.Max);
	TestEqual(TEXT("Name kept"), Copy->GetDisplayName(), FString(TEXT("Changed")));
	TestEqual(TEXT("Id kept"), Copy->Id, Id);

	UCrowdPersonalityProfile* New = Library->Create();
	TestFalse(TEXT("No source, no reset"), Library->ResetToSource(*New));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLibraryClamp, "CrowdCrush.Personalities.Library.Clamp", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLibraryClamp::RunTest(const FString& Parameters) {
	UCrowdPersonalityProfile* Profile = NewObject<UCrowdPersonalityProfile>();
	Profile->Pace.Min = 1.5f;
	Profile->Pace.Max = -1.f;
	Profile->WalkSpeed = FFloatInterval(0.1f, 5.f);
	Profile->PersonalSpace = FFloatInterval(2.f, 0.f);
	Profile->ClampValues();
	TestEqual(TEXT("Pace.Min"), Profile->Pace.Min, 0.f);
	TestEqual(TEXT("Pace.Max"), Profile->Pace.Max, 1.f);
	TestEqual(TEXT("WalkSpeed.Min"), Profile->WalkSpeed.Min, 0.3f);
	TestEqual(TEXT("WalkSpeed.Max"), Profile->WalkSpeed.Max, 3.f);
	TestEqual(TEXT("PersonalSpace.Min"), Profile->PersonalSpace.Min, 0.15f);
	TestEqual(TEXT("PersonalSpace.Max"), Profile->PersonalSpace.Max, 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLevelSpawner, "CrowdCrush.Personalities.Library.LevelSpawnerUsesCopy", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLevelSpawner::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	const TArray<TObjectPtr<UCrowdPersonalityProfile>> Assets = UCrowdPersonalityProfile::FindAll();
	if (!TestTrue(TEXT("Some assets"), Assets.Num() > 0)) return false;
	UCrowdPersonalityProfile* Asset = Assets[0];

	ASpawnerWaypoint* Spawner = nullptr;
	CrowdCrushTests::FTestWorld TestWorld([&](UWorld& World) {
		Spawner = World.SpawnActor<ASpawnerWaypoint>(FVector::ZeroVector, FRotator::ZeroRotator);
		Spawner->personality = Asset;	// As a level would have it
	});
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library exists"), Library) || !TestNotNull(TEXT("Spawner"), Spawner)) return false;
	UCrowdPersonalityProfile* Copy = Library->FindCopyOfAsset(FSoftObjectPath(Asset));
	if (!TestNotNull(TEXT("Copy of the asset"), Copy)) return false;
	TestTrue(TEXT("Spawner uses the copy"), Spawner->personality == Copy);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesDeletedStandIn, "CrowdCrush.Personalities.Library.DeletedIsStandIn", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesDeletedStandIn::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library exists"), Library)) return false;
	UCrowdPersonalityProfile* Gone = Library->Create();
	TestTrue(TEXT("Rename"), Library->RenamePersonality(*Gone, TEXT("Gone")));
	const FGuid Id = Gone->Id;
	Library->Delete(*Gone, nullptr);
	TestNull(TEXT("Not found by id"), Library->FindById(Id));
	TestFalse(TEXT("Not listed"), Library->GetAll().Contains(Gone));
	// Its agents keep its name and colour: the replay's stand-in for its id is the object itself
	TestTrue(TEXT("Its own stand-in"), Library->GetOrMakeStandIn(Id, TEXT("Other name"), FLinearColor::Red) == Gone);
	TestEqual(TEXT("Name kept"), Gone->GetDisplayName(), FString(TEXT("Gone")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLongNames, "CrowdCrush.Personalities.Library.LongNames", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLongNames::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const FString Long = FString::ChrN(200, TEXT('x'));
	UCrowdPersonalityProfile* Renamed = Library->Create();
	TestTrue(TEXT("Rename"), Library->RenamePersonality(*Renamed, Long));
	TestEqual(TEXT("Cut by a rename"), Renamed->GetDisplayName().Len(), UCrowdPersonalityLibrary::MaxNameLength);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Their file: saved, read, merged with the team's, repaired
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedRoundTrip, "CrowdCrush.Personalities.SharedFile.RoundTrip", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedRoundTrip::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	FGuid OfficeId;
	FGuid CrazyId;
	FGuid DeletedId;
	FGuid ReplacementId;
	{
		CrowdCrushTests::FTestWorld TestWorld;
		UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
		if (!TestNotNull(TEXT("Library"), Library) || !TestTrue(TEXT("Has defaults"), Library->GetAll().Num() >= 3)) return false;
		// Three of the defaults: edited, deleted, and given to the deleted one's spawners
		UCrowdPersonalityProfile* Office = Library->GetAll()[0];
		UCrowdPersonalityProfile* Deleted = Library->GetAll()[1];
		UCrowdPersonalityProfile* Replacement = Library->GetAll()[2];
		TestTrue(TEXT("Rename"), Library->RenamePersonality(*Office, TEXT("Office worker")));
		Office->Pace = FCrowdFloatRange(0.1f, 0.2f);
		Library->MarkChanged();
		UCrowdPersonalityProfile* Crazy = Library->Create();
		TestTrue(TEXT("Rename new"), Library->RenamePersonality(*Crazy, TEXT("Crazy")));
		OfficeId = Office->Id;
		CrazyId = Crazy->Id;
		DeletedId = Deleted->Id;
		ReplacementId = Replacement->Id;
		Library->Delete(*Deleted, Replacement);
		FString Error;
		TestTrue(TEXT("Saved"), Library->SaveIfChanged(Error));
		TestFalse(TEXT("Nothing left unsaved"), Library->HasUnsavedChanges());
	}
	TestTrue(TEXT("The file is written"), IFileManager::Get().FileExists(*PersonalityFiles.TeamFile));
	TestFalse(TEXT("No temporary file left"), IFileManager::Get().FileExists(*(PersonalityFiles.TeamFile + TEXT(".tmp"))));

	// Another session (another station, another day) reads the same
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* Office = Library->FindById(OfficeId);
	if (TestNotNull(TEXT("Office worker"), Office)) {
		TestEqual(TEXT("Its name"), Office->GetDisplayName(), FString(TEXT("Office worker")));
		TestEqual(TEXT("Its edited Pace"), Office->Pace.Min, 0.1f);
	}
	TestNotNull(TEXT("Crazy"), Library->FindById(CrazyId));
	TestNull(TEXT("The deleted default isn't made again"), Library->FindById(DeletedId));
	bool bDeleted = false;
	const UCrowdPersonalityProfile* Followed = Library->ResolveId(DeletedId, bDeleted);
	TestTrue(TEXT("Its replacement remembered"), bDeleted && Followed != nullptr && Followed->Id == ReplacementId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedAutosave, "CrowdCrush.Personalities.SharedFile.Autosave", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedAutosave::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	IFileManager& FileManager = IFileManager::Get();
	FString Error;

	// Nothing changed: nothing written (a first start writes no file of its own)
	TestFalse(TEXT("Nothing to save"), Library->HasUnsavedChanges());
	TestTrue(TEXT("Saving nothing"), Library->SaveIfChanged(Error));
	TestFalse(TEXT("No file"), FileManager.FileExists(*PersonalityFiles.TeamFile));

	// A slider moved: saved once asked, then nothing left
	Library->GetAll()[0]->Pace = FCrowdFloatRange(0.3f, 0.4f);
	Library->MarkChanged();
	TestTrue(TEXT("Unsaved"), Library->HasUnsavedChanges());
	TestTrue(TEXT("Saved"), Library->SaveIfChanged(Error));
	TestFalse(TEXT("Saved now"), Library->HasUnsavedChanges());
	const FString Saved = CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.TeamFile);
	TestTrue(TEXT("The file has it"), Saved.Contains(TEXT("0.3")));

	// A save that can't be written: reported, the old file kept, the changes kept, not tried again until the next edit
	FileManager.MakeDirectory(*(PersonalityFiles.TeamFile + TEXT(".tmp")), true);	// In the way of the new file
	AddExpectedErrorPlain(TEXT("Personalities not saved"), EAutomationExpectedErrorFlags::Contains, 1);
	Library->Create();
	TestFalse(TEXT("Failed"), Library->SaveIfChanged(Error));
	TestFalse(TEXT("With a reason"), Error.IsEmpty());
	TestTrue(TEXT("Still unsaved"), Library->HasUnsavedChanges());
	FString Again;
	TestFalse(TEXT("Not tried again for the same changes"), Library->SaveIfChanged(Again));
	TestEqual(TEXT("The same reason"), Again, Error);
	TestEqual(TEXT("The old file untouched"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.TeamFile), Saved);

	// The next edit tries again
	FileManager.DeleteDirectory(*(PersonalityFiles.TeamFile + TEXT(".tmp")), false, true);
	Library->MarkChanged();
	TestTrue(TEXT("Saved after the next edit"), Library->SaveIfChanged(Error));
	TestFalse(TEXT("Saved now"), Library->HasUnsavedChanges());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedFirstLaunch, "CrowdCrush.Personalities.SharedFile.FirstLaunchFromTeamFile", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedFirstLaunch::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles(true);	// The game: the player's own copy
	const FString Team = PersonalityTestUtil::SharedFileJson({ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Team one"), 0.5f, 0.5f) });
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, Team);

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	TestNotNull(TEXT("Starts from the team's"), Library->FindByName(TEXT("Team one")));
	TestFalse(TEXT("No copy of its own until something changes"), IFileManager::Get().FileExists(*PersonalityFiles.UserFile));
	Library->Create();
	FString Error;
	TestTrue(TEXT("Saved"), Library->SaveIfChanged(Error));
	const FString Own = CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.UserFile);
	TestTrue(TEXT("Its own copy has the team's and its own"), Own.Contains(TEXT("Team one")) && Own.Contains(UCrowdPersonalityLibrary::NewPersonalityName));
	TestEqual(TEXT("The team's file untouched"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.TeamFile), Team);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedUserKept, "CrowdCrush.Personalities.SharedFile.UserFileNotOverwritten", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedUserKept::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles(true);
	const FString Team = PersonalityTestUtil::SharedFileJson({ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Team only"), 0.5f, 0.5f) });
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, Team);
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.UserFile,
		PersonalityTestUtil::SharedFileJson({ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Mine"), 0.5f, 0.5f) }));

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	TestNotNull(TEXT("The player's own"), Library->FindByName(TEXT("Mine")));
	TestNotNull(TEXT("And what the team's file adds"), Library->FindByName(TEXT("Team only")));
	Library->Create();
	FString Error;
	TestTrue(TEXT("Saved"), Library->SaveIfChanged(Error));
	TestTrue(TEXT("Saved to the player's own"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.UserFile).Contains(TEXT("Mine")));
	TestEqual(TEXT("The team's file untouched"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.TeamFile), Team);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedNewAssets, "CrowdCrush.Personalities.SharedFile.NewAssetsAdded", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedNewAssets::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	const TArray<TObjectPtr<UCrowdPersonalityProfile>> Assets = UCrowdPersonalityProfile::FindAll();
	if (!TestTrue(TEXT("At least three assets"), Assets.Num() >= 3)) return false;
	const FSoftObjectPath Edited(Assets[0].Get());
	const FSoftObjectPath DeletedOnPurpose(Assets[1].Get());
	const FSoftObjectPath New(Assets[2].Get());
	// A file with the first asset's copy edited, the second's deleted, and no copy of the rest (assets added since)
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(UCrowdPersonalityLibrary::GetAssetCopyId(Edited)), TEXT("Edited"), 0.9f, 1.f, Edited.ToString()) },
		{ FString::Printf(TEXT("{\"Id\":\"%s\",\"Replacement\":\"\"}"), *PersonalityTestUtil::IdString(UCrowdPersonalityLibrary::GetAssetCopyId(DeletedOnPurpose))) }));

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* EditedCopy = Library->FindCopyOfAsset(Edited);
	if (TestNotNull(TEXT("The edited copy"), EditedCopy)) {
		TestEqual(TEXT("Its edits kept"), EditedCopy->Pace.Min, 0.9f);
		TestEqual(TEXT("Its name kept"), EditedCopy->GetDisplayName(), FString(TEXT("Edited")));
	}
	TestNull(TEXT("A deleted one isn't made again"), Library->FindCopyOfAsset(DeletedOnPurpose));
	const UCrowdPersonalityProfile* NewCopy = Library->FindCopyOfAsset(New);
	if (TestNotNull(TEXT("A new asset gets its copy"), NewCopy)) {
		TestEqual(TEXT("With its fixed id"), NewCopy->Id, UCrowdPersonalityLibrary::GetAssetCopyId(New));
	}
	TestEqual(TEXT("All but the deleted one"), Library->GetAll().Num(), Assets.Num() - 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedNewer, "CrowdCrush.Personalities.SharedFile.NewerVersionNotOverwritten", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedNewer::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	// Its fields changed so they don't convert into this build's: refused by its version, not taken for a broken file
	const FString Newer = TEXT("{\"Version\":99,\"Personalities\":\"a different shape\"}");
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, Newer);

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	TestEqual(TEXT("The defaults"), Library->GetAll().Num(), UCrowdPersonalityProfile::FindAll().Num());
	TestFalse(TEXT("Said so"), Library->GetLoadWarning().IsEmpty());
	AddExpectedErrorPlain(TEXT("Personalities not saved"), EAutomationExpectedErrorFlags::Contains, 1);
	Library->Create();
	FString Error;
	TestFalse(TEXT("Not saved over"), Library->SaveIfChanged(Error));
	TestEqual(TEXT("The newer file untouched"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.TeamFile), Newer);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedRepair, "CrowdCrush.Personalities.SharedFile.Repair", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedRepair::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	// Out of range, and an id that can't be read (a hand edit)
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Odd"), 2.f, -1.f),
		  PersonalityTestUtil::PersonalityJson(TEXT("not an id"), TEXT("No id"), 0.5f, 0.5f) }));

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* Odd = Library->FindByName(TEXT("Odd"));
	if (TestNotNull(TEXT("Loaded"), Odd)) {
		TestEqual(TEXT("Pace.Min clamped"), Odd->Pace.Min, 0.f);
		TestEqual(TEXT("Pace.Max clamped"), Odd->Pace.Max, 1.f);
	}
	const UCrowdPersonalityProfile* NoId = Library->FindByName(TEXT("No id"));
	TestTrue(TEXT("Given an id"), NoId != nullptr && NoId->Id.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedRepeatedId, "CrowdCrush.Personalities.SharedFile.RepeatedId", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedRepeatedId::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	// Two teammates' edits merged in git: the same id twice
	const FGuid G = FGuid::NewGuid();
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(G), TEXT("Alpha"), 0.1f, 0.1f),
		  PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(G), TEXT("Beta"), 0.9f, 0.9f) }));

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* Alpha = Library->FindByName(TEXT("Alpha"));
	const UCrowdPersonalityProfile* Beta = Library->FindByName(TEXT("Beta"));
	if (!TestNotNull(TEXT("Alpha"), Alpha) || !TestNotNull(TEXT("Beta"), Beta)) return false;
	TestEqual(TEXT("The first keeps the id"), Alpha->Id, G);
	TestTrue(TEXT("The second gets a new one"), Beta->Id.IsValid() && Beta->Id != G);
	TestEqual(TEXT("Each keeps its values"), Beta->Pace.Min, 0.9f);
	// Saved, so stations saved now refer to an id the file has next session
	TestTrue(TEXT("The repair is to be saved"), Library->HasUnsavedChanges());
	const FGuid BetaId = Beta->Id;
	FString Error;
	TestTrue(TEXT("Saved"), Library->SaveIfChanged(Error));
	TestTrue(TEXT("The file has Beta's new id"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.TeamFile).Contains(PersonalityTestUtil::IdString(BetaId)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedRepeatedName, "CrowdCrush.Personalities.SharedFile.RepeatedName", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedRepeatedName::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	// Two teammates each made a "Commuter"
	const FGuid G1 = FGuid::NewGuid();
	const FGuid G2 = FGuid::NewGuid();
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(G1), TEXT("Commuter"), 0.1f, 0.1f),
		  PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(G2), TEXT("Commuter"), 0.9f, 0.9f) }));

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* First = Library->FindById(G1);
	const UCrowdPersonalityProfile* Second = Library->FindById(G2);
	if (!TestNotNull(TEXT("First"), First) || !TestNotNull(TEXT("Second"), Second)) return false;
	TestEqual(TEXT("First keeps the name"), First->GetDisplayName(), FString(TEXT("Commuter")));
	TestEqual(TEXT("Second made unique"), Second->GetDisplayName(), FString(TEXT("Commuter 2")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedMissingFields, "CrowdCrush.Personalities.SharedFile.MissingFieldsGetClassDefaults", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedMissingFields::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	// A hand-edited or merged file with only some values: the rest are UCrowdPersonalityProfile's class defaults, read
	// from the class (the file keeps no copy of them)
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Sparse"), 0.9f, 0.95f) }));

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* Loaded = Library->FindByName(TEXT("Sparse"));
	const UCrowdPersonalityProfile* Defaults = GetDefault<UCrowdPersonalityProfile>();
	if (!TestNotNull(TEXT("Loaded"), Loaded)) return false;
	TestEqual(TEXT("Pace from the file"), Loaded->Pace.Min, 0.9f);
	TestEqual(TEXT("Curiosity.Min: the class default"), Loaded->Curiosity.Min, Defaults->Curiosity.Min);
	TestEqual(TEXT("Curiosity.Max: the class default"), Loaded->Curiosity.Max, Defaults->Curiosity.Max);
	TestEqual(TEXT("Defiance.Max: the class default"), Loaded->Defiance.Max, Defaults->Defiance.Max);
	TestEqual(TEXT("WalkSpeed.Min: the class default"), Loaded->WalkSpeed.Min, Defaults->WalkSpeed.Min);
	TestEqual(TEXT("WalkSpeed.Max: the class default"), Loaded->WalkSpeed.Max, Defaults->WalkSpeed.Max);
	TestEqual(TEXT("PersonalSpace.Min: the class default"), Loaded->PersonalSpace.Min, Defaults->PersonalSpace.Min);
	TestEqual(TEXT("Colour: the class default"), Loaded->DebugColor, Defaults->DebugColor);
	TestTrue(TEXT("No source"), Loaded->SourceAsset.IsNull());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedUnknownValue, "CrowdCrush.Personalities.SharedFile.UnknownValueIgnored", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedUnknownValue::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	// A value the class doesn't have (a property renamed or removed since the file was saved): ignored with a warning,
	// the others still load
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson({ FString::Printf(
		TEXT("{\"Id\":\"%s\",\"Name\":\"Old\",\"Values\":{\"Hurry\":{\"Min\":0.1,\"Max\":0.2},\"Pace\":{\"Min\":0.8,\"Max\":0.9}}}"),
		*PersonalityTestUtil::IdString(FGuid::NewGuid())) }));
	AddExpectedErrorPlain(TEXT("Hurry isn't one a personality has"), EAutomationExpectedErrorFlags::Contains, 1);

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* Loaded = Library->FindByName(TEXT("Old"));
	if (!TestNotNull(TEXT("Loaded"), Loaded)) return false;
	TestEqual(TEXT("Pace still loaded"), Loaded->Pace.Min, 0.8f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedNameRepair, "CrowdCrush.Personalities.SharedFile.NameRepair", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedNameRepair::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	// Hand edits: an empty name, one padded with spaces, one far too long
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT(""), 0.5f, 0.5f),
		  PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("  Commuter "), 0.5f, 0.5f),
		  PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), FString::ChrN(200, TEXT('y')), 0.5f, 0.5f) }));

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* Empty = Library->FindByName(UCrowdPersonalityLibrary::NewPersonalityName);
	TestNotNull(TEXT("An empty name: the new one's"), Empty);
	TestTrue(TEXT("Transient, as the library's own"), Empty && Empty->HasAnyFlags(RF_Transient));
	const UCrowdPersonalityProfile* Commuter = Library->FindByName(TEXT("Commuter"));
	TestTrue(TEXT("Trimmed"), Commuter != nullptr && Commuter->DisplayName == TEXT("Commuter"));
	TestNotNull(TEXT("Cut to the longest name"), Library->FindByName(FString::ChrN(UCrowdPersonalityLibrary::MaxNameLength, TEXT('y'))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedTeamAdditions, "CrowdCrush.Personalities.SharedFile.TeamAdditionsReachPlayers", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedTeamAdditions::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles(true);
	const FGuid Shared = FGuid::NewGuid();
	const FGuid TeamNew = FGuid::NewGuid();
	const FGuid DeletedByPlayer = FGuid::NewGuid();
	const FGuid DeletedByTeam = FGuid::NewGuid();
	// A later build's team file: a personality both have, one the team added since, one the player deleted, and a deletion
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(Shared), TEXT("Shared"), 0.1f, 0.1f),
		  PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(TeamNew), TEXT("Team new"), 0.5f, 0.5f),
		  PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(DeletedByPlayer), TEXT("Deleted by me"), 0.5f, 0.5f),
		  PersonalityTestUtil::PersonalityJson(TEXT("not an id"), TEXT("Broken id"), 0.5f, 0.5f) },
		{ FString::Printf(TEXT("{\"Id\":\"%s\",\"Replacement\":\"\"}"), *PersonalityTestUtil::IdString(DeletedByTeam)) }));
	// The player's copy: their edit of the shared one, their own deletion, and one of the team's they still have
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.UserFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(Shared), TEXT("Shared, my way"), 0.9f, 0.9f),
		  PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(DeletedByTeam), TEXT("Team deleted"), 0.5f, 0.5f) },
		{ FString::Printf(TEXT("{\"Id\":\"%s\",\"Replacement\":\"\"}"), *PersonalityTestUtil::IdString(DeletedByPlayer)) }));
	const FString Own = CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.UserFile);

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	const UCrowdPersonalityProfile* Mine = Library->FindById(Shared);
	TestTrue(TEXT("The player's edit kept"), Mine != nullptr && Mine->Pace.Min == 0.9f && Mine->DisplayName == TEXT("Shared, my way"));
	TestNotNull(TEXT("What the team added since reaches the player"), Library->FindById(TeamNew));
	TestNull(TEXT("What the player deleted stays deleted"), Library->FindById(DeletedByPlayer));
	TestNotNull(TEXT("What the player still has is kept"), Library->FindById(DeletedByTeam));
	TestNull(TEXT("A team entry whose id can't be read isn't added (it would come again every time)"), Library->FindByName(TEXT("Broken id")));
	TestEqual(TEXT("The player's copy isn't written for it"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.UserFile), Own);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedRecovers, "CrowdCrush.Personalities.SharedFile.RecoversInterruptedSave", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedRecovers::RunTest(const FString& Parameters) {
	{
		// Cut short after the old file went: the new one, whole, takes its place
		CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
		CrowdCrushTests::FTempPersonalityFiles::Write(FCrowdPersonalityFile::GetTempPath(PersonalityFiles.TeamFile), PersonalityTestUtil::SharedFileJson(
			{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Saved last"), 0.5f, 0.5f) }));
		CrowdCrushTests::FTestWorld TestWorld;
		UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
		if (!TestNotNull(TEXT("Library"), Library)) return false;
		TestNotNull(TEXT("The interrupted save's personalities"), Library->FindByName(TEXT("Saved last")));
		TestTrue(TEXT("It took the file's place"), IFileManager::Get().FileExists(*PersonalityFiles.TeamFile));
	}
	{
		// A half-written one is not taken
		CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
		CrowdCrushTests::FTempPersonalityFiles::Write(FCrowdPersonalityFile::GetTempPath(PersonalityFiles.TeamFile), TEXT("{\"Version\":1,\"Personal"));
		CrowdCrushTests::FTestWorld TestWorld;
		UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
		if (!TestNotNull(TEXT("Library"), Library)) return false;
		TestFalse(TEXT("Not taken"), IFileManager::Get().FileExists(*PersonalityFiles.TeamFile));
		TestEqual(TEXT("The defaults"), Library->GetAll().Num(), UCrowdPersonalityProfile::FindAll().Num());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedSavedAtEnd, "CrowdCrush.Personalities.SharedFile.SavedWhenWorldEnds", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedSavedAtEnd::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	{
		// An edit the window hadn't saved yet when the station closed (another one opened, or the map)
		CrowdCrushTests::FTestWorld TestWorld;
		UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
		if (!TestNotNull(TEXT("Library"), Library)) return false;
		UCrowdPersonalityProfile* Late = Library->Create();
		TestTrue(TEXT("Rename"), Library->RenamePersonality(*Late, TEXT("Edited at the end")));
		TestTrue(TEXT("Not saved yet"), Library->HasUnsavedChanges());
	}
	TestTrue(TEXT("Saved as the world ended"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.TeamFile).Contains(TEXT("Edited at the end")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedUnreadableTeam, "CrowdCrush.Personalities.SharedFile.UnreadableTeamFileLeftAlone", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedUnreadableTeam::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;	// The editor: the team's file, in git
	const FString Conflict = TEXT("{\n<<<<<<< HEAD\n\"Version\":1\n=======\n\"Version\":1\n>>>>>>> theirs\n}");
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, Conflict);

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	TestEqual(TEXT("The defaults"), Library->GetAll().Num(), UCrowdPersonalityProfile::FindAll().Num());
	TestFalse(TEXT("Said so"), Library->GetLoadWarning().IsEmpty());
	// A git conflict is settled in git: the file isn't moved or saved over
	AddExpectedErrorPlain(TEXT("Personalities not saved"), EAutomationExpectedErrorFlags::Contains, 1);
	Library->Create();
	FString Error;
	TestFalse(TEXT("Not saved over"), Library->SaveIfChanged(Error));
	TestEqual(TEXT("Left as it is"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.TeamFile), Conflict);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesSharedUnreadableOwn, "CrowdCrush.Personalities.SharedFile.UnreadableOwnCopySetAside", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesSharedUnreadableOwn::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles(true);	// The game: the player's own copy
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Team one"), 0.5f, 0.5f) }));
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.UserFile, TEXT("{ not json"));

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	TestNotNull(TEXT("Starts again from the team's"), Library->FindByName(TEXT("Team one")));
	TestFalse(TEXT("Said so"), Library->GetLoadWarning().IsEmpty());
	TArray<FString> SetAside;
	IFileManager::Get().FindFiles(SetAside, *(FPaths::GetPath(PersonalityFiles.UserFile) / TEXT("Personalities.json.bad-*")), true, false);
	TestEqual(TEXT("Set aside, not deleted"), SetAside.Num(), 1);
	Library->Create();
	FString Error;
	TestTrue(TEXT("A new copy saved"), Library->SaveIfChanged(Error));
	TestTrue(TEXT("Readable, with the team's"), CrowdCrushTests::FTempPersonalityFiles::Read(PersonalityFiles.UserFile).Contains(TEXT("Team one")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Stations refer to them by id (layout version 14)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLayoutRoundTrip, "CrowdCrush.Personalities.Layout.RoundTrip", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLayoutRoundTrip::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	if (!TestTrue(TEXT("Has defaults"), Library->GetAll().Num() > 0)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("CrowdCrushTest_Personalities"));

	UCrowdPersonalityProfile* Office = Library->GetAll()[0];
	TestTrue(TEXT("Rename"), Library->RenamePersonality(*Office, TEXT("Office worker")));
	UCrowdPersonalityProfile* Night = Library->Create();
	TestTrue(TEXT("Rename new"), Library->RenamePersonality(*Night, TEXT("Night shift")));
	if (!TestNotNull(TEXT("Spawner A"), PersonalityTestUtil::PlaceSpawner(*Layout, 0, Office))
		|| !TestNotNull(TEXT("Spawner B"), PersonalityTestUtil::PlaceSpawner(*Layout, 1000, Night))
		|| !TestNotNull(TEXT("Spawner C"), PersonalityTestUtil::PlaceSpawner(*Layout, 2000, nullptr))) return false;	// Saved with no id, name or asset

	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	TestFalse(TEXT("The station keeps no personalities of its own"),
		CrowdCrushTests::FTempPersonalityFiles::Read(FLayoutSaveLoad::GetLayoutFilePath(Name)).Contains(TEXT("\"personalities\""), ESearchCase::IgnoreCase));
	Layout->DeleteAllObjects();
	UCrowdPersonalityProfile* Later = Library->Create();	// Made after the station was saved: loading it doesn't drop it
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;

	TestTrue(TEXT("The shared personalities are as they were"), Library->GetAll().Contains(Later) && Library->GetAll().Contains(Office));
	const ASpawnerWaypoint* LoadedA = PersonalityTestUtil::FindSpawnerAt(*Layout, 0);
	const ASpawnerWaypoint* LoadedB = PersonalityTestUtil::FindSpawnerAt(*Layout, 1000);
	const ASpawnerWaypoint* LoadedC = PersonalityTestUtil::FindSpawnerAt(*Layout, 2000);
	if (!TestNotNull(TEXT("A"), LoadedA) || !TestNotNull(TEXT("B"), LoadedB) || !TestNotNull(TEXT("C"), LoadedC)) return false;
	TestTrue(TEXT("A on Office worker itself"), LoadedA->personality == Office);
	TestTrue(TEXT("B on Night shift itself"), LoadedB->personality == Night);
	TestNull(TEXT("C still has none"), LoadedC->personality.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLayoutCrossStation, "CrowdCrush.Personalities.Layout.CrossStation", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLayoutCrossStation::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;

	// Two stations using the same personality
	UCrowdPersonalityProfile* Crazy = Library->Create();
	TestTrue(TEXT("Rename"), Library->RenamePersonality(*Crazy, TEXT("Crazy")));
	FString Message;
	PersonalityTestUtil::PlaceSpawner(*Layout, 0, Crazy);
	if (!TestTrue(TEXT("Save station A"), FLayoutSaveLoad::Save(*Layout, Files.Reserve(TEXT("CrowdCrushTest_StationA")), Message))) return false;
	Layout->DeleteAllObjects();
	PersonalityTestUtil::PlaceSpawner(*Layout, 1000, Crazy);
	if (!TestTrue(TEXT("Save station B"), FLayoutSaveLoad::Save(*Layout, Files.Reserve(TEXT("CrowdCrushTest_StationB")), Message))) return false;

	// Edited in one place, no station saved since: every station uses the new definition
	Crazy->WalkSpeed = FFloatInterval(2.5f, 2.6f);
	const int32 Count = Library->GetAll().Num();
	for (const TCHAR* Station : { TEXT("CrowdCrushTest_StationA"), TEXT("CrowdCrushTest_StationB"), TEXT("CrowdCrushTest_StationA") }) {
		if (!TestTrue(TEXT("Switch station"), FLayoutSaveLoad::Load(*Layout, Station, Message))) return false;
		const ASpawnerWaypoint* Spawner = Layout->GetObjects().IsEmpty() ? nullptr : Cast<ASpawnerWaypoint>(Layout->GetObjects()[0].Actor);
		if (!TestNotNull(TEXT("Its spawner"), Spawner)) continue;
		TestTrue(TEXT("On the shared Crazy"), Spawner->personality == Crazy);
		TestEqual(TEXT("With the edited walking speed"), Spawner->personality->WalkSpeed.Min, 2.5f);
	}
	TestEqual(TEXT("Switching stations adds or drops none"), Library->GetAll().Num(), Count);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLayoutDeletedUnopened, "CrowdCrush.Personalities.Layout.DeletedInUnopenedStation", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLayoutDeletedUnopened::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	CrowdCrushTests::FTempLayoutFiles Files;
	FGuid ReplacementId;
	{
		// Session 1: stations A (on Crazy) and B (on Gone) saved and closed; then Crazy deleted for Calm, Gone for none
		CrowdCrushTests::FTestWorld TestWorld;
		ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
		UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
		if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
		UCrowdPersonalityProfile* Crazy = Library->Create();
		UCrowdPersonalityProfile* Calm = Library->Create();
		UCrowdPersonalityProfile* Gone = Library->Create();
		ReplacementId = Calm->Id;
		FString Message;
		PersonalityTestUtil::PlaceSpawner(*Layout, 0, Crazy);
		TestTrue(TEXT("Save A"), FLayoutSaveLoad::Save(*Layout, Files.Reserve(TEXT("CrowdCrushTest_A")), Message));
		Layout->DeleteAllObjects();
		PersonalityTestUtil::PlaceSpawner(*Layout, 0, Gone);
		TestTrue(TEXT("Save B"), FLayoutSaveLoad::Save(*Layout, Files.Reserve(TEXT("CrowdCrushTest_B")), Message));
		Layout->DeleteAllObjects();
		TestEqual(TEXT("No spawner in the open station uses Crazy"), Library->Delete(*Crazy, Calm), 0);
		Library->Delete(*Gone, nullptr);
		FString Error;
		TestTrue(TEXT("Saved"), Library->SaveIfChanged(Error));
	}
	// Session 2: the stations get the replacements when opened, the same each time until they're saved
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	AddExpectedErrorPlain(TEXT("was deleted"), EAutomationExpectedErrorFlags::Contains, 3);
	FString Message;
	for (int32 Opening = 0; Opening < 2; ++Opening) {
		if (!TestTrue(TEXT("Open A"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_A"), Message))) return false;
		const ASpawnerWaypoint* Spawner = PersonalityTestUtil::FindSpawnerAt(*Layout, 0);
		if (TestNotNull(TEXT("A's spawner"), Spawner)) {
			TestTrue(TEXT("Given the replacement"), Spawner->personality.Get() != nullptr && Spawner->personality->Id == ReplacementId);
		}
	}
	if (!TestTrue(TEXT("Open B"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_B"), Message))) return false;
	const ASpawnerWaypoint* OnGone = PersonalityTestUtil::FindSpawnerAt(*Layout, 0);
	if (TestNotNull(TEXT("B's spawner"), OnGone)) {
		TestNull(TEXT("Deleted with none: none"), OnGone->personality.Get());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLayoutVersion13, "CrowdCrush.Personalities.Layout.Version13", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLayoutVersion13::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	const TArray<TObjectPtr<UCrowdPersonalityProfile>> Assets = UCrowdPersonalityProfile::FindAll();
	if (!TestTrue(TEXT("Some assets"), Assets.Num() > 0)) return false;
	const UCrowdPersonalityProfile* Asset = Assets[0];

	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	// A version 13 spawner names its personality by asset path, in Personality
	Files.Write(TEXT("CrowdCrushTest_V13"), PersonalityTestUtil::StationJson(13, { PersonalityTestUtil::SpawnerJson(0, FString(), FString(), Asset->GetPathName()) }));
	UCrowdPersonalityProfile* Crazy = Library->Create();	// Loading an older station leaves the shared personalities alone
	const int32 Count = Library->GetAll().Num();

	FString Message;
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V13"), Message))) return false;
	const ASpawnerWaypoint* Spawner = PersonalityTestUtil::FindSpawnerAt(*Layout, 0);
	if (!TestNotNull(TEXT("Spawner loaded"), Spawner)) return false;
	TestTrue(TEXT("On the shared copy of the asset"), Spawner->personality.Get() != nullptr
		&& Spawner->personality == Library->FindCopyOfAsset(FSoftObjectPath(Asset)));
	TestEqual(TEXT("The shared personalities unchanged"), Library->GetAll().Num(), Count);
	TestTrue(TEXT("Crazy still there"), Library->GetAll().Contains(Crazy));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLayoutUnknownId, "CrowdCrush.Personalities.Layout.UnknownIdFallsBack", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLayoutUnknownId::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	UCrowdPersonalityProfile* Crazy = Library->Create();
	TestTrue(TEXT("Rename"), Library->RenamePersonality(*Crazy, TEXT("Crazy")));
	Crazy->SourceAsset = FSoftObjectPath(TEXT("/Game/Test/PP_Crazy.PP_Crazy"));
	// Ids the shared file doesn't have (it was lost, or the station came from another machine)
	Files.Write(TEXT("CrowdCrushTest_UnknownId"), PersonalityTestUtil::StationJson(14, {
		PersonalityTestUtil::SpawnerJson(0, PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("crazy")),
		PersonalityTestUtil::SpawnerJson(1000, PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Renamed since"), TEXT("/Game/Test/PP_Crazy.PP_Crazy")),
		PersonalityTestUtil::SpawnerJson(2000, PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("Nobody")) }));
	AddExpectedErrorPlain(TEXT("isn't in the shared personalities"), EAutomationExpectedErrorFlags::Contains, 3);

	FString Message;
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_UnknownId"), Message))) return false;
	const ASpawnerWaypoint* ByName = PersonalityTestUtil::FindSpawnerAt(*Layout, 0);
	const ASpawnerWaypoint* ByAsset = PersonalityTestUtil::FindSpawnerAt(*Layout, 1000);
	const ASpawnerWaypoint* Neither = PersonalityTestUtil::FindSpawnerAt(*Layout, 2000);
	if (!TestNotNull(TEXT("1"), ByName) || !TestNotNull(TEXT("2"), ByAsset) || !TestNotNull(TEXT("3"), Neither)) return false;
	TestTrue(TEXT("By its name"), ByName->personality == Crazy);
	TestTrue(TEXT("By its asset"), ByAsset->personality == Crazy);
	TestNull(TEXT("Neither: none"), Neither->personality.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLayoutNoId, "CrowdCrush.Personalities.Layout.SpawnerWithoutId", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLayoutNoId::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	UCrowdPersonalityProfile* Merged = Library->Create();
	TestTrue(TEXT("Rename"), Library->RenamePersonality(*Merged, TEXT("Merged")));
	const FString AssetPath = TEXT("/Game/Mass/Config/Personalities/PP_Merged.PP_Merged");
	Merged->SourceAsset = FSoftObjectPath(AssetPath);
	// An older build's spawner merged into a version 14 station: its asset path, no id; one by name for a hand edit
	Files.Write(TEXT("CrowdCrushTest_NoId"), PersonalityTestUtil::StationJson(14,
		{ PersonalityTestUtil::SpawnerJson(0, FString(), FString(), AssetPath), PersonalityTestUtil::SpawnerJson(1000, FString(), TEXT("merged")) }));
	AddExpectedErrorPlain(TEXT("isn't in the shared personalities"), EAutomationExpectedErrorFlags::Contains, 1);	// The one by name

	FString Message;
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_NoId"), Message))) return false;
	const ASpawnerWaypoint* ByAsset = PersonalityTestUtil::FindSpawnerAt(*Layout, 0);
	const ASpawnerWaypoint* ByName = PersonalityTestUtil::FindSpawnerAt(*Layout, 1000);
	if (!TestNotNull(TEXT("Spawner 1"), ByAsset) || !TestNotNull(TEXT("Spawner 2"), ByName)) return false;
	TestTrue(TEXT("By its asset"), ByAsset->personality == Merged);
	TestTrue(TEXT("By its name"), ByName->personality == Merged);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLayoutAssetCopyDeleted, "CrowdCrush.Personalities.Layout.AssetCopyDeleted", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLayoutAssetCopyDeleted::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	const TArray<TObjectPtr<UCrowdPersonalityProfile>> Assets = UCrowdPersonalityProfile::FindAll();
	if (!TestTrue(TEXT("Some assets"), Assets.Num() > 0)) return false;
	const FSoftObjectPath Asset(Assets[0].Get());
	// The asset's own copy deleted, its spawners given Calm; a duplicate of it kept (made from the same asset)
	CrowdCrushTests::FTempPersonalityFiles PersonalityFiles;
	const FGuid Calm = FGuid::NewGuid();
	CrowdCrushTests::FTempPersonalityFiles::Write(PersonalityFiles.TeamFile, PersonalityTestUtil::SharedFileJson(
		{ PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(Calm), TEXT("Calm"), 0.5f, 0.5f),
		  PersonalityTestUtil::PersonalityJson(PersonalityTestUtil::IdString(FGuid::NewGuid()), TEXT("A copy of it"), 0.5f, 0.5f, Asset.ToString()) },
		{ FString::Printf(TEXT("{\"Id\":\"%s\",\"Replacement\":\"%s\"}"), *PersonalityTestUtil::IdString(UCrowdPersonalityLibrary::GetAssetCopyId(Asset)),
			*PersonalityTestUtil::IdString(Calm)) }));

	// Everything that names only the asset gets what its copy's deletion gave, not the asset nor the duplicate: a level's
	// spawner, and a version 13 station
	ASpawnerWaypoint* LevelSpawner = nullptr;
	CrowdCrushTests::FTestWorld TestWorld([&](UWorld& World) {
		LevelSpawner = World.SpawnActor<ASpawnerWaypoint>(FVector::ZeroVector, FRotator::ZeroRotator);
		LevelSpawner->personality = Assets[0];
	});
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library) || !TestNotNull(TEXT("Level spawner"), LevelSpawner)) return false;
	const UCrowdPersonalityProfile* Replacement = Library->FindById(Calm);
	TestTrue(TEXT("The level's spawner"), LevelSpawner->personality == Replacement);

	CrowdCrushTests::FTempLayoutFiles Files;
	Files.Write(TEXT("CrowdCrushTest_V13Deleted"), PersonalityTestUtil::StationJson(13, { PersonalityTestUtil::SpawnerJson(1000, FString(), FString(), Asset.ToString()) }));
	AddExpectedErrorPlain(TEXT("was deleted"), EAutomationExpectedErrorFlags::Contains, 1);
	FString Message;
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V13Deleted"), Message))) return false;
	const ASpawnerWaypoint* Spawner = PersonalityTestUtil::FindSpawnerAt(*Layout, 1000);
	if (TestNotNull(TEXT("Its spawner"), Spawner)) {
		TestTrue(TEXT("A version 13 station's"), Spawner->personality == Replacement);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesLayoutAssetHeld, "CrowdCrush.Personalities.Layout.AssetHeldLoadsAsCopy", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesLayoutAssetHeld::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	const TArray<TObjectPtr<UCrowdPersonalityProfile>> Assets = UCrowdPersonalityProfile::FindAll();
	if (!TestTrue(TEXT("Some assets"), Assets.Num() > 0)) return false;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	// The asset itself, as code outside the editor may set it: saved by its path, loaded as its shared copy
	if (!TestNotNull(TEXT("Spawner"), PersonalityTestUtil::PlaceSpawner(*Layout, 0, Assets[0]))) return false;

	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, TEXT("CrowdCrushTest_AssetHeld"), Message))) return false;
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_AssetHeld"), Message))) return false;
	const ASpawnerWaypoint* Loaded = PersonalityTestUtil::FindSpawnerAt(*Layout, 0);
	if (!TestNotNull(TEXT("Loaded"), Loaded)) return false;
	TestTrue(TEXT("On the shared copy of the asset"), Loaded->personality.Get() != nullptr
		&& Loaded->personality == Library->FindCopyOfAsset(FSoftObjectPath(Assets[0].Get())));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Undo, copy / paste and the layout replay track refer to them by id
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesUndoRename, "CrowdCrush.Personalities.Undo.SurvivesRename", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesUndoRename::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* Undo = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout"), Layout) || !TestNotNull(TEXT("Undo"), Undo) || !TestNotNull(TEXT("Library"), Library)) return false;
	UCrowdPersonalityProfile* P = Library->Create();
	UCrowdPersonalityProfile* Q = Library->Create();
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector::ZeroVector));
	if (!TestNotNull(TEXT("Spawner"), Spawner)) return false;
	Spawner->personality = P;

	Undo->RecordChange({ Spawner }, [&] { Spawner->personality = Q; });
	TestTrue(TEXT("Rename P"), Library->RenamePersonality(*P, TEXT("Renamed")));
	TestTrue(TEXT("Undo"), Undo->Undo().bApplied);
	TestTrue(TEXT("Back on P, renamed since"), Spawner->personality == P);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesUndoSerialize, "CrowdCrush.Personalities.Undo.SerializeId", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesUndoSerialize::RunTest(const FString& Parameters) {
	FLayoutObjectState State;
	State.Personality = FGuid::NewGuid();
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	State.Serialize(Writer, FLayoutReplayTrack::Version);
	FLayoutObjectState Read;
	FMemoryReader Reader(Bytes);
	Read.Serialize(Reader, FLayoutReplayTrack::Version);
	TestFalse(TEXT("Read"), Reader.IsError());
	TestEqual(TEXT("Same id"), Read.Personality, State.Personality);
	TestTrue(TEXT("No asset"), Read.PersonalityAsset.IsNull());

	// A version 4 stream (before personalities had ids) holds the asset's path where the id now is: the same bytes as
	// the old code (an FString after SpawnWidth)
	const FString AssetPath = TEXT("/Game/Mass/Config/Personalities/PP_Tourist.PP_Tourist");
	FLayoutObjectState OldState;
	OldState.PersonalityAsset = FSoftObjectPath(AssetPath);
	TArray<uint8> Old;
	FMemoryWriter OldWriter(Old);
	OldState.Serialize(OldWriter, 4);
	FLayoutObjectState ReadOld;
	FMemoryReader OldReader(Old);
	ReadOld.Serialize(OldReader, 4);
	TestFalse(TEXT("Version 4 read"), OldReader.IsError());
	TestFalse(TEXT("No id"), ReadOld.Personality.IsValid());
	TestEqual(TEXT("The asset's path"), ReadOld.PersonalityAsset, FSoftObjectPath(AssetPath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesUndoReplacement, "CrowdCrush.Personalities.Undo.FollowsReplacement", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesUndoReplacement::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	UCrowdPersonalityProfile* P = Library->Create();
	UCrowdPersonalityProfile* Q = Library->Create();
	UCrowdPersonalityProfile* R = Library->Create();
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector::ZeroVector));
	if (!TestNotNull(TEXT("Spawner"), Spawner)) return false;
	Spawner->personality = P;
	FLayoutObjectState State;
	State.Refresh(*Spawner);

	// The user gave P's spawners Q: a state from before the delete (undo, a copy) follows that choice
	Library->Delete(*P, Q);
	Spawner->personality = nullptr;
	State.ApplyTo(*Spawner);
	TestTrue(TEXT("On the replacement"), Spawner->personality == Q);

	// Through a later delete too, and to none when the last was deleted without one
	Library->Delete(*Q, R);
	State.ApplyTo(*Spawner);
	TestTrue(TEXT("On the replacement's replacement"), Spawner->personality == R);
	AddExpectedErrorPlain(TEXT("no longer exists"), EAutomationExpectedErrorFlags::Contains, 1);
	Library->Delete(*R, nullptr);
	State.ApplyTo(*Spawner);
	State.ApplyTo(*Spawner);	// Warned once per id, not every time
	TestNull(TEXT("None at the end"), Spawner->personality.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesUndoOtherSession, "CrowdCrush.Personalities.Undo.OtherSessionByAsset", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesUndoOtherSession::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	if (!TestTrue(TEXT("Has defaults"), Library->GetAll().Num() > 0)) return false;
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector::ZeroVector));
	if (!TestNotNull(TEXT("Spawner"), Spawner)) return false;

	// A personality made on another machine: an id this library doesn't have, but the same asset
	const UCrowdPersonalityProfile* Copy = Library->GetAll()[0];
	FLayoutObjectState State;
	State.Refresh(*Spawner);
	State.Personality = FGuid::NewGuid();
	State.PersonalityAsset = Copy->SourceAsset;
	State.ApplyTo(*Spawner);
	TestTrue(TEXT("This session's copy of the same asset"), Spawner->personality == Copy);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesUndoResolved, "CrowdCrush.Personalities.Undo.ResolvedMatchesApplied", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesUndoResolved::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout"), Layout) || !TestNotNull(TEXT("Library"), Library)) return false;
	if (!TestTrue(TEXT("Has defaults"), Library->GetAll().Num() > 0)) return false;
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector::ZeroVector));
	if (!TestNotNull(TEXT("Spawner"), Spawner)) return false;

	// What a seek does: compare the object with the recorded state as applying it would leave it, so applying it once
	// is enough (a deleted personality, or a version 4 track's asset path, isn't a difference on every seek)
	auto AppliedMatches = [&](const FLayoutObjectState& Recorded) {
		Recorded.ApplyTo(*Spawner);
		FLayoutObjectState Live;
		Live.Refresh(*Spawner);
		return Recorded.MatchesApplied(Live, *Spawner);
	};
	FLayoutObjectState Legacy;
	Legacy.Refresh(*Spawner);
	Legacy.Personality.Invalidate();
	Legacy.PersonalityAsset = Library->GetAll()[0]->SourceAsset;
	TestTrue(TEXT("A version 4 state (asset path)"), AppliedMatches(Legacy));
	TestTrue(TEXT("It applied the copy"), Spawner->personality == Library->GetAll()[0]);

	UCrowdPersonalityProfile* P = Library->Create();
	Spawner->personality = P;
	FLayoutObjectState Deleted;
	Deleted.Refresh(*Spawner);
	AddExpectedErrorPlain(TEXT("no longer exists"), EAutomationExpectedErrorFlags::Contains, 1);
	Library->Delete(*P, nullptr);
	TestTrue(TEXT("A deleted personality"), AppliedMatches(Deleted));
	FLayoutObjectState LiveWithNone;
	LiveWithNone.Refresh(*Spawner);
	TestFalse(TEXT("A real difference still is one"), Legacy.MatchesApplied(LiveWithNone, *Spawner));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesDeleteNoUndoStep, "CrowdCrush.Personalities.Undo.DeleteMakesNoStep", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesDeleteNoUndoStep::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* Undo = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Layout"), Layout) || !TestNotNull(TEXT("Undo"), Undo) || !TestNotNull(TEXT("Library"), Library)) return false;
	UCrowdPersonalityProfile* P = Library->Create();
	UCrowdPersonalityProfile* Q = Library->Create();
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector::ZeroVector));
	if (!TestNotNull(TEXT("Spawner"), Spawner)) return false;
	Spawner->personality = P;
	Undo->ClearHistory();

	// The spawner is selected (watched) when its personality is deleted, as the panel's Delete does it, just after an
	// edit of it that hasn't settled into a step yet
	const TArray<TWeakObjectPtr<AActor>> Selection{ Spawner };
	Undo->Update(Selection, false);
	Spawner->batchCount = 7;
	Undo->Update(Selection, false);
	Undo->RecordPendingChanges();
	Library->Delete(*P, Q);
	Undo->ForgetPendingChanges();
	for (int32 Frame = 0; Frame <= ULayoutUndoRedoSystem::SettleFrames + 1; ++Frame) {
		Undo->Update(Selection, false);
	}
	TestTrue(TEXT("On the replacement"), Spawner->personality == Q);
	TestEqual(TEXT("Only the edit is a step, not the delete"), Undo->GetUndoStepCount(), 1);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The crowd replay records each agent's personality by id, with its name and colour
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesReplayDeleted, "CrowdCrush.Personalities.Replay.ResolveDeleted", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesReplayDeleted::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;

	// (Deleted this session: Replay.RunFromHereDeleted.) Never in this session (a replay file from another): a stand-in with the recorded name and colour, the same each time
	const FString Unknown = PersonalityTestUtil::IdString(FGuid::NewGuid());
	const UCrowdPersonalityProfile* StandIn = CrowdReplay::ResolveRecordedProfile(*Library, Unknown, TEXT("Recorded"), FLinearColor(0.f, 0.f, 1.f, 1.f));
	if (TestNotNull(TEXT("Stand-in"), StandIn)) {
		TestEqual(TEXT("Recorded name"), StandIn->GetDisplayName(), FString(TEXT("Recorded")));
		TestEqual(TEXT("Recorded colour"), StandIn->DebugColor, FLinearColor(0.f, 0.f, 1.f, 1.f));
		TestFalse(TEXT("Not listed"), Library->GetAll().Contains(StandIn));
		TestNull(TEXT("Not found by id"), Library->FindById(StandIn->Id));
	}
	TestTrue(TEXT("The same stand-in again"), CrowdReplay::ResolveRecordedProfile(*Library, Unknown, TEXT("Recorded"), FLinearColor::White) == StandIn);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesReplayOldPath, "CrowdCrush.Personalities.Replay.ResolveOldPath", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesReplayOldPath::RunTest(const FString& Parameters) {
	PersonalityTestUtil::WaitForAssets();
	const TArray<TObjectPtr<UCrowdPersonalityProfile>> Assets = UCrowdPersonalityProfile::FindAll();
	if (!TestTrue(TEXT("Some assets"), Assets.Num() > 0)) return false;
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library"), Library)) return false;
	// A recording from before ids names the asset
	const UCrowdPersonalityProfile* Resolved = CrowdReplay::ResolveRecordedProfile(*Library, Assets[0]->GetPathName(), FString(), FLinearColor::White);
	TestTrue(TEXT("The shared copy of the asset"), Resolved != nullptr && Resolved == Library->FindCopyOfAsset(FSoftObjectPath(Assets[0].Get())));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesReplayRunDeleted, "CrowdCrush.Personalities.Replay.RunFromHereDeleted", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesReplayRunDeleted::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityProfile* P = nullptr;
	const TArray<const UCrowdPersonalityProfile*> Profiles = PersonalityTestUtil::RunFromHereAfter(*this, *TestWorld.World, P,
		[](UCrowdPersonalityLibrary& Library, UCrowdPersonalityProfile& Profile) { Library.Delete(Profile, nullptr); });
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestEqual(TEXT("The three agents of 1 s"), Profiles.Num(), 3) || !Library) return false;
	for (const UCrowdPersonalityProfile* Profile : Profiles) {
		if (!TestNotNull(TEXT("A personality profile"), Profile)) continue;
		TestEqual(TEXT("The recorded name"), Profile->GetDisplayName(), FString(TEXT("Recorded name")));
		TestEqual(TEXT("The recorded colour"), Profile->DebugColor, FLinearColor(0.f, 1.f, 0.f, 1.f));
		TestFalse(TEXT("Not one of the shared ones"), Library->GetAll().Contains(Profile));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesReplayRunRenamed, "CrowdCrush.Personalities.Replay.RunFromHereRenamed", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesReplayRunRenamed::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdPersonalityProfile* P = nullptr;
	const TArray<const UCrowdPersonalityProfile*> Profiles = PersonalityTestUtil::RunFromHereAfter(*this, *TestWorld.World, P,
		[](UCrowdPersonalityLibrary& Library, UCrowdPersonalityProfile& Profile) { Library.RenamePersonality(Profile, TEXT("Renamed since")); });
	if (!TestEqual(TEXT("The three agents of 1 s"), Profiles.Num(), 3)) return false;
	for (const UCrowdPersonalityProfile* Profile : Profiles) {
		TestTrue(TEXT("The personality itself"), Profile == P);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesReplayDeletedKeepsFuture, "CrowdCrush.Personalities.Replay.DeletedKeepsFuture", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesReplayDeletedKeepsFuture::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(&World);
	if (!TestNotNull(TEXT("Replay"), Run.Replay) || !TestNotNull(TEXT("Library"), Library)) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	if (!TestNotNull(TEXT("Spawner"), Run.Spawner)) return false;
	UCrowdPersonalityProfile* P = Library->Create();
	Run.Spawner->personality = P;
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.SpawnBatch();
	Run.Advance(2.0);

	// Deleting a personality isn't a layout edit: the spawner already has none, as seeking would leave it, so nothing is
	// applied (or warned about) and Run from Here still follows the recording
	Library->Delete(*P, nullptr);
	Run.Replay->Seek(1.0);
	Run.Replay->Seek(1.5);
	Run.Replay->Seek(1.0);
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestTrue(TEXT("Following the recording"), Run.Replay->IsGuiding());
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Every value of the class is copied and saved
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalitiesContracts, "CrowdCrush.Personalities.Contracts.ValuesKnown", CC_TEST_FLAGS)
bool FCrowdCrushPersonalitiesContracts::RunTest(const FString& Parameters) {
	// Every value a personality has (its properties but the name and what the library sets) is found by reflection
	// (GetValueProperties), copied by CopyValuesFrom and saved and loaded through the personality file, with no list of
	// them anywhere else (defaults: SharedFile.MissingFieldsGetClassDefaults)
	const TSet<FName> NotValues{ TEXT("DisplayName"), TEXT("Id"), TEXT("SourceAsset") };
	const TArray<FProperty*> ValueProperties = UCrowdPersonalityProfile::GetValueProperties();
	UCrowdPersonalityProfile* Source = NewObject<UCrowdPersonalityProfile>();
	Source->Pace = FCrowdFloatRange(0.11f, 0.12f);
	Source->Curiosity = FCrowdFloatRange(0.21f, 0.22f);
	Source->Sociability = FCrowdFloatRange(0.31f, 0.32f);
	Source->Patience = FCrowdFloatRange(0.41f, 0.42f);
	Source->Nervousness = FCrowdFloatRange(0.51f, 0.52f);
	Source->Defiance = FCrowdFloatRange(0.61f, 0.62f);
	Source->WalkSpeed = FFloatInterval(0.71f, 0.72f);
	Source->PersonalSpace = FFloatInterval(0.81f, 0.82f);
	Source->DebugColor = FLinearColor(0.1f, 0.2f, 0.3f, 1.f);
	Source->DisabledChance = 0.91f;
	Source->BlockedZones = uint8(ECrowdZoneKind::Escalator);
	UCrowdPersonalityProfile* Copy = NewObject<UCrowdPersonalityProfile>();
	Copy->CopyValuesFrom(*Source);
	const FCrowdPersonalityFileEntry Saved = FCrowdPersonalityFileEntry::FromProfile(*Source);
	UCrowdPersonalityProfile* Loaded = NewObject<UCrowdPersonalityProfile>();
	Saved.ToProfile(*Loaded);

	int32 Values = 0;
	for (TFieldIterator<FProperty> It(UCrowdPersonalityProfile::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It) {
		const FProperty* Property = *It;
		if (NotValues.Contains(Property->GetFName())) {
			continue;
		}
		++Values;
		const FString Name = Property->GetName();
		TestTrue(*FString::Printf(TEXT("%s is a value"), *Name), ValueProperties.Contains(Property));
		TestTrue(*FString::Printf(TEXT("%s copied"), *Name), Property->Identical_InContainer(Source, Copy));
		TestTrue(*FString::Printf(TEXT("%s saved and loaded"), *Name), Property->Identical_InContainer(Source, Loaded));
	}
	TestEqual(TEXT("The eleven values"), Values, 11);
	TestEqual(TEXT("All of them and only them"), ValueProperties.Num(), 11);
	TestEqual(TEXT("The six traits"), UCrowdPersonalityProfile::GetTraitProperties().Num(), 6);
	return true;
}

#endif
