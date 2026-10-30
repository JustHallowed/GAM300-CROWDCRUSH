// Fill out your copyright notice in the Description page of Project Settings.


#include "StationBrowserSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameMapsSettings.h"
#include "Kismet/GameplayStatics.h"
#include "StationBrowserGameMode.h"
#include "StationMapSettings.h"
#include "StationMarker.h"

#include <imgui.h>

FString UStationBrowserSubsystem::LastMapLevel;
FString UStationBrowserSubsystem::LastStationLevel;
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

	// Anywhere but the map and the station opened from it (e.g. the start menu or a project) there's no map to go
	// back to. Nor in a new game instance (a new PIE session), whatever the level.
	if (StateOwner.Get() != InWorld.GetGameInstance() || StationBrowserLevelName(InWorld) != LastStationLevel)
	{
		LastMapLevel.Reset();
		LastStationLevel.Reset();
	}
}

void UStationBrowserSubsystem::ApplyStationList(UWorld& InWorld)
{
	for (const FStationMapEntry& Entry : GetDefault<UStationMapSettings>()->Stations)
	{
		// A marker already placed on this building takes the list's name and level
		AStationMarker* Marker = nullptr;
		for (TActorIterator<AStationMarker> It(&InWorld); It; ++It)
		{
			if (It->OsmBuildingId == Entry.OsmBuildingId)
			{
				Marker = *It;
				break;
			}
		}

		if (Marker)
		{
			Marker->StationName = Entry.StationName;
			Marker->TargetLevel = Entry.Level;
			continue;
		}

		// Otherwise a new one. Its BeginPlay moves it onto the building's footprint.
		Marker = InWorld.SpawnActorDeferred<AStationMarker>(AStationMarker::StaticClass(), FTransform::Identity);
		if (Marker)
		{
			Marker->StationName = Entry.StationName;
			Marker->OsmBuildingId = Entry.OsmBuildingId;
			Marker->TargetLevel = Entry.Level;
			Marker->FinishSpawning(FTransform::Identity);
		}
	}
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

void UStationBrowserSubsystem::OpenStation(const TSoftObjectPtr<UWorld>& Level)
{
	if (Level.IsNull()) return;

	LastMapLevel = StationBrowserLevelName(*GetWorld());
	// In PIE the marker's soft reference can carry the PIE prefix too
	LastStationLevel = UWorld::RemovePIEPrefix(Level.ToSoftObjectPath().GetLongPackageName());
	StateOwner = GetWorld()->GetGameInstance();
	UGameplayStatics::OpenLevelBySoftObjectPtr(this, Level);
}

bool UStationBrowserSubsystem::CanReturnToMap() const
{
	return !LastMapLevel.IsEmpty() && StateOwner.Get() == GetWorld()->GetGameInstance() && !IsStationMap()
		&& StationBrowserLevelName(*GetWorld()) == LastStationLevel;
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
	if (CanReturnToMap())
	{
		bOpenReturnToMapPopup = true;
	}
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
	// The map is only opened from the start menu, so no project is open here: just reopen the menu level
	if (ImGui::Button("Back to menu"))
	{
		UGameplayStatics::OpenLevel(this, FName(*UGameMapsSettings::GetGameDefaultMap()));
	}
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
