// Fill out your copyright notice in the Description page of Project Settings.


#include "StationBrowserSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameMapsSettings.h"
#include "Kismet/GameplayStatics.h"
#include "OsmMapActor.h"
#include "StationBrowserGameMode.h"
#include "StationMapSettings.h"
#include "StationMarker.h"

#include <imgui.h>

DEFINE_LOG_CATEGORY_STATIC(LogStationBrowser, Log, All);

FOpenStationHandler UStationBrowserSubsystem::OpenStationHandler;
FHasUnsavedChangesHandler UStationBrowserSubsystem::HasUnsavedChangesHandler;
FString UStationBrowserSubsystem::LastMapLevel;
FString UStationBrowserSubsystem::StationLevel;
bool UStationBrowserSubsystem::bStationOpening = false;
TWeakObjectPtr<const UWorld> UStationBrowserSubsystem::StationWorld;
TWeakObjectPtr<const UGameInstance> UStationBrowserSubsystem::StateOwner;

namespace
{
	const char* const ReturnToMapPopupName = "Back to map?";

	// Package name of a world without the editor's PIE prefix (OpenLevel adds it back in PIE)
	FString StationBrowserLevelName(const UWorld& World)
	{
		return UWorld::RemovePIEPrefix(World.GetOutermost()->GetName());
	}
}

bool UStationBrowserSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UStationBrowserSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	if (IsStationMap())
	{
		ApplyStationList(InWorld);
		return;
	}

	// The world OpenStation opened is the station. Anywhere after it (e.g. the start menu or a project, or the default
	// map if opening the station failed) there's no map to go back to. Nor in a new game instance (a new PIE session).
	if (bStationOpening && StateOwner.Get() == InWorld.GetGameInstance() && StationBrowserLevelName(InWorld) == StationLevel)
	{
		StationWorld = &InWorld;
	}
	else
	{
		LastMapLevel.Reset();
		StationWorld.Reset();
	}
	bStationOpening = false;
}

TArray<FStationMarkerSpec> UStationBrowserSubsystem::MakeStationMarkerSpecs(const TArray<FOsmStation>& DatabaseStations,
	const UStationMapSettings& Settings)
{
	TArray<FStationMarkerSpec> Specs;
	TArray<bool> RowUsed;
	RowUsed.SetNumZeroed(Settings.Stations.Num());

	for (const FOsmStation& Station : DatabaseStations)
	{
		const int32 RowIndex = Settings.Stations.IndexOfByPredicate([&Station](const FStationMapEntry& Entry) {
			return UStationMapSettings::StationNamesMatch(Entry.StationName, Station.Name);
		});
		if (RowIndex == INDEX_NONE && !Settings.bShowAllStations) continue;

		FStationMarkerSpec& Spec = Specs.AddDefaulted_GetRef();
		Spec.StationName = Station.Name;
		Spec.StationId = Station.Id;
		Spec.OsmBuildingId = Station.BuildingId;
		Spec.Location = Station.Location;
		if (RowIndex != INDEX_NONE)
		{
			const FStationMapEntry& Entry = Settings.Stations[RowIndex];
			RowUsed[RowIndex] = true;
			Spec.StationName = Entry.StationName;
			Spec.TargetStation = Entry.TargetStation;
			if (Entry.OsmBuildingId != 0) Spec.OsmBuildingId = Entry.OsmBuildingId;
		}
	}

	// Rows the database has no station for (e.g. the prof's database, which has none) need their building
	for (int32 RowIndex = 0; RowIndex < Settings.Stations.Num(); ++RowIndex)
	{
		const FStationMapEntry& Entry = Settings.Stations[RowIndex];
		if (RowUsed[RowIndex]) continue;

		const bool bDuplicate = DatabaseStations.ContainsByPredicate([&Entry](const FOsmStation& Station) {
			return UStationMapSettings::StationNamesMatch(Entry.StationName, Station.Name);
		});
		if (bDuplicate)
		{
			UE_LOG(LogStationBrowser, Warning, TEXT("Station map: the row %s is for a station an earlier row already has; it's ignored"),
				*Entry.StationName);
			continue;
		}
		if (Entry.OsmBuildingId == 0)
		{
			UE_LOG(LogStationBrowser, Warning, TEXT("Station map: %s isn't a station in the map's database and has no Osm Building Id, so it isn't shown"),
				*Entry.StationName);
			continue;
		}
		FStationMarkerSpec& Spec = Specs.AddDefaulted_GetRef();
		Spec.StationName = Entry.StationName;
		Spec.OsmBuildingId = Entry.OsmBuildingId;
		Spec.TargetStation = Entry.TargetStation;
	}

	// One building, one marker. Stations near one station building (within 150 m, decided when the database was built), or a row's building
	// override, can share it: the stations with a layout claim buildings first, and a station that loses its building
	// shows its own outline or point instead (a row-only station has nothing else, so it isn't shown).
	TSet<int64> ClaimedBuildings;
	TArray<int32> ClaimOrder;
	for (int32 Index = 0; Index < Specs.Num(); ++Index)
	{
		if (!Specs[Index].TargetStation.IsEmpty()) ClaimOrder.Add(Index);
	}
	for (int32 Index = 0; Index < Specs.Num(); ++Index)
	{
		if (Specs[Index].TargetStation.IsEmpty()) ClaimOrder.Add(Index);
	}
	TArray<int32> Unshown;
	for (const int32 Index : ClaimOrder)
	{
		FStationMarkerSpec& Spec = Specs[Index];
		if (Spec.OsmBuildingId == 0) continue;
		if (!ClaimedBuildings.Contains(Spec.OsmBuildingId))
		{
			ClaimedBuildings.Add(Spec.OsmBuildingId);
			continue;
		}
		UE_LOG(LogStationBrowser, Log, TEXT("Station map: %s's building %lld also shows another station; %s"),
			*Spec.StationName, Spec.OsmBuildingId, Spec.StationId != 0 ? TEXT("it's shown at its own point") : TEXT("it isn't shown"));
		Spec.OsmBuildingId = 0;
		if (Spec.StationId == 0) Unshown.Add(Index);
	}
	Unshown.Sort();
	for (int32 Index = Unshown.Num() - 1; Index >= 0; --Index)
	{
		Specs.RemoveAt(Unshown[Index]);
	}
	return Specs;
}

void UStationBrowserSubsystem::PlaceStationMarkers(UWorld& World, const TArray<FStationMarkerSpec>& Specs)
{
	// Markers placed in the level, by building. Each takes over the station on its building, once; the markers spawned
	// below aren't in it, so a station never takes over another station's marker.
	TMap<int64, AStationMarker*> Placed;
	for (TActorIterator<AStationMarker> It(&World); It; ++It)
	{
		if (It->OsmBuildingId == 0) continue;
		if (Placed.Contains(It->OsmBuildingId))
		{
			UE_LOG(LogStationBrowser, Warning, TEXT("Station map: two markers are placed on building %lld; only %s is used"),
				It->OsmBuildingId, *Placed[It->OsmBuildingId]->GetName());
			continue;
		}
		Placed.Add(It->OsmBuildingId, *It);
	}

	for (const FStationMarkerSpec& Spec : Specs)
	{
		AStationMarker* Marker = nullptr;
		if (Spec.OsmBuildingId != 0 && Placed.RemoveAndCopyValue(Spec.OsmBuildingId, Marker))
		{
			Marker->StationName = Spec.StationName;
			Marker->StationId = Spec.StationId;
			Marker->TargetStation = Spec.TargetStation;
			continue;
		}

		// Otherwise a new one at the station's point. Its BeginPlay moves it onto the footprint.
		const FTransform At(Spec.Location);
		Marker = World.SpawnActorDeferred<AStationMarker>(AStationMarker::StaticClass(), At);
		if (Marker)
		{
			Marker->StationName = Spec.StationName;
			Marker->StationId = Spec.StationId;
			Marker->OsmBuildingId = Spec.OsmBuildingId;
			Marker->TargetStation = Spec.TargetStation;
			Marker->FinishSpawning(At);
		}
	}
}

void UStationBrowserSubsystem::ApplyStationList(UWorld& InWorld)
{
	TArray<FOsmStation> DatabaseStations;
	for (TActorIterator<AOsmMapActor> It(&InWorld); It; ++It)
	{
		It->GetStations(DatabaseStations);
		break;
	}
	PlaceStationMarkers(InWorld, MakeStationMarkerSpecs(DatabaseStations, *GetDefault<UStationMapSettings>()));
}

TStatId UStationBrowserSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UStationBrowserSubsystem, STATGROUP_Tickables);
}

bool UStationBrowserSubsystem::IsStationMap() const
{
	const AGameModeBase* GameMode = GetWorld()->GetAuthGameMode();
	return GameMode && GameMode->IsA<AStationBrowserGameMode>();
}

void UStationBrowserSubsystem::OpenStation(const FString& StationName)
{
	if (StationName.IsEmpty()) return;

	if (!OpenStationHandler.IsBound())
	{
		OpenStationError = FString::Printf(TEXT("%s can't be opened: nothing opens stations (no project system)"), *StationName);
		UE_LOG(LogStationBrowser, Warning, TEXT("%s"), *OpenStationError);
		return;
	}
	// The handler only starts the level change (OpenLevel), so the station's world begins play later
	FString MapPath;
	if (!OpenStationHandler.Execute(this, StationName, MapPath, OpenStationError))
	{
		UE_LOG(LogStationBrowser, Warning, TEXT("Can't open %s: %s"), *StationName, *OpenStationError);
		return;
	}
	OpenStationError.Reset();
	LastMapLevel = StationBrowserLevelName(*GetWorld());
	StationLevel = MapPath;
	StateOwner = GetWorld()->GetGameInstance();
	bStationOpening = true;
}

void UStationBrowserSubsystem::NotifyStationReopening(const UWorld* World)
{
	if (World && StationWorld.Get() == World && StateOwner.Get() == World->GetGameInstance())
	{
		bStationOpening = true;
	}
}

bool UStationBrowserSubsystem::CanReturnToMap() const
{
	return !LastMapLevel.IsEmpty() && StateOwner.Get() == GetWorld()->GetGameInstance() && !IsStationMap()
		&& StationWorld.Get() == GetWorld();
}

void UStationBrowserSubsystem::ReturnToMap()
{
	if (CanReturnToMap())
	{
		UGameplayStatics::OpenLevel(this, FName(*LastMapLevel));
	}
}

void UStationBrowserSubsystem::RequestReturnToMap()
{
	if (!CanReturnToMap())
	{
		return;
	}
	// Nothing to lose: no need to ask
	if (HasUnsavedChangesHandler.IsBound() && !HasUnsavedChangesHandler.Execute(this))
	{
		ReturnToMap();
		return;
	}
	bOpenReturnToMapPopup = true;
}

void UStationBrowserSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const ImGui::FScopedContext ScopedContext;
	if (!ScopedContext)
	{
		return;
	}

	if (IsStationMap())
	{
		DrawMapHint();
		return;
	}
	if (!CanReturnToMap())
	{
		return;
	}

	// M asks to return to the map, like File > Back to Map. Not while typing in an ImGui field or while a popup
	// (this one, Exit, ...) is open. ImGui sees the key even when one of its panels has keyboard focus.
	if (!ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)
		&& ImGui::IsKeyPressed(ImGuiKey_M, false))
	{
		RequestReturnToMap();
	}
	DrawReturnToMapPopup();
}

// How-to hint at the bottom centre of the game window, with Back to menu
void UStationBrowserSubsystem::DrawMapHint()
{
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(ImVec2(MainViewport->WorkPos.x + MainViewport->WorkSize.x * 0.5f, MainViewport->WorkPos.y + MainViewport->WorkSize.y - 10.f), ImGuiCond_Always, ImVec2(0.5f, 1.f));
	ImGui::SetNextWindowBgAlpha(0.6f);
	ImGui::Begin("Station map", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
	ImGui::Text("Click a station to open its crowd simulation");
	ImGui::TextDisabled("WASD / arrows or right-drag: pan    Mouse wheel: zoom");
	if (!OpenStationError.IsEmpty())
	{
		ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", TCHAR_TO_UTF8(*OpenStationError));
	}
	// The map is only opened from the start menu, so no project is open here: just reopen the menu level
	if (ImGui::Button("Back to menu"))
	{
		UGameplayStatics::OpenLevel(this, FName(*UGameMapsSettings::GetGameDefaultMap()));
	}
	// The map data is OpenStreetMap's, under the ODbL, which requires this credit wherever the map is shown
	ImGui::SameLine();
	ImGui::TextDisabled("Map data (c) OpenStreetMap contributors");
	ImGui::End();
}

// Asks before going back to the map, since anything not saved is lost
void UStationBrowserSubsystem::DrawReturnToMapPopup()
{
	if (bOpenReturnToMapPopup)
	{
		ImGui::OpenPopup(ReturnToMapPopupName);
		bOpenReturnToMapPopup = false;
	}

	bool bReturn = false;
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal(ReturnToMapPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::Text("Unsaved changes will be lost.\nSave your layout first if needed.");
		if (ImGui::Button("Back to map"))
		{
			bReturn = true;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	if (bReturn)
	{
		ReturnToMap();
	}
}
