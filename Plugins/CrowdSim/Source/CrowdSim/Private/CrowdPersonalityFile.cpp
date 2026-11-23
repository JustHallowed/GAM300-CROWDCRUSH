#include "CrowdPersonalityFile.h"
#include "CrowdPersonalityProfile.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogCrowdPersonalityFile, Log, All);

FCrowdPersonalityFileEntry FCrowdPersonalityFileEntry::FromProfile(const UCrowdPersonalityProfile& Profile) {
	FCrowdPersonalityFileEntry Saved;
	Saved.Id = Profile.Id.ToString(EGuidFormats::DigitsWithHyphens);
	Saved.Name = Profile.GetDisplayName();
	Saved.Source = Profile.SourceAsset.ToString();
	Saved.Values.JsonObject = MakeShared<FJsonObject>();
	for (FProperty* Property : UCrowdPersonalityProfile::GetValueProperties()) {
		const TSharedPtr<FJsonValue> Value = FJsonObjectConverter::UPropertyToJsonValue(Property, Property->ContainerPtrToValuePtr<void>(&Profile));
		if (Value.IsValid()) {
			Saved.Values.JsonObject->SetField(Property->GetName(), Value);
		}
	}
	return Saved;
}

void FCrowdPersonalityFileEntry::ToProfile(UCrowdPersonalityProfile& Profile) const {
	FGuid ParsedId;
	Profile.Id = FGuid::Parse(Id, ParsedId) ? ParsedId : FGuid();
	Profile.DisplayName = Name;
	Profile.SourceAsset = FSoftObjectPath(Source);
	if (!Values.JsonObject.IsValid()) {
		return;
	}
	// By name (any case, as the rest of the file); what the file doesn't have keeps the class default
	const TArray<FProperty*> Properties = UCrowdPersonalityProfile::GetValueProperties();
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Values.JsonObject->Values) {
		FProperty* const* Property = Properties.FindByPredicate([&Field](const FProperty* Candidate) {
			return Candidate->GetName().Equals(Field.Key, ESearchCase::IgnoreCase);
		});
		if (!Property) {
			UE_LOG(LogCrowdPersonalityFile, Warning, TEXT("Personality \"%s\": the personality file's value %s isn't one a personality has (renamed or removed since?), ignored"),
				*Name, *Field.Key);
			continue;
		}
		if (!FJsonObjectConverter::JsonValueToUProperty(Field.Value, *Property, (*Property)->ContainerPtrToValuePtr<void>(&Profile))) {
			UE_LOG(LogCrowdPersonalityFile, Warning, TEXT("Personality \"%s\": its value %s in the personality file can't be read, it keeps the default"), *Name, *Field.Key);
		}
	}
}

ECrowdPersonalityFileRead FCrowdPersonalityFile::Read(const FString& Path, FCrowdPersonalityFile& Out) {
	if (!IFileManager::Get().FileExists(*Path)) {
		return ECrowdPersonalityFileRead::Missing;
	}
	FString Json;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Json, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid()) {
		return ECrowdPersonalityFileRead::Unreadable;
	}
	// The version first (any case, as the converter matches names): a newer file may not convert into these structs
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Root->Values) {
		double Version = 0.0;
		if (Field.Key.Equals(TEXT("Version"), ESearchCase::IgnoreCase) && Field.Value.IsValid() && Field.Value->TryGetNumber(Version)
			&& Version > CurrentVersion) {
			return ECrowdPersonalityFileRead::Newer;
		}
	}
	return FJsonObjectConverter::JsonObjectToUStruct(Root.ToSharedRef(), &Out) ? ECrowdPersonalityFileRead::Read : ECrowdPersonalityFileRead::Unreadable;
}

bool FCrowdPersonalityFile::Write(const FString& Path, FString& OutError) const {
	FString Json;
	if (!FJsonObjectConverter::UStructToJsonObjectString(*this, Json)) {
		OutError = TEXT("the personalities couldn't be written as JSON");
		return false;
	}
	IFileManager& FileManager = IFileManager::Get();
	const FString TempPath = GetTempPath(Path);
	FileManager.MakeDirectory(*FPaths::GetPath(Path), true);
	if (!FFileHelper::SaveStringToFile(Json, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
		OutError = FString::Printf(TEXT("%s couldn't be written (read-only, or no space?)"), *TempPath);
		return false;
	}
	// bDoNotRetryOrError: the engine would otherwise sleep and retry on the game thread for seconds on a locked file
	if (!FileManager.Move(*Path, *TempPath, true, true, false, true)) {
		OutError = FString::Printf(TEXT("%s couldn't be replaced (open elsewhere?); the new one is in %s"), *Path, *TempPath);
		return false;
	}
	return true;
}
