// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "StationBrowserSubsystem.generated.h"

class UGameInstance;

/**
 * Moves between the station map and the simulation levels.
 * - On the map (game mode AStationBrowserGameMode): draws a short how-to hint and a Back to menu button, and
 *   applies the station list (UStationMapSettings): updates the marker placed on each listed building, or spawns one.
 * - OpenStation: opens a station's simulation level and remembers the map.
 * - ReturnToMap: opens the remembered map. Only for the station opened from the map: any other level (the start
 *   menu, a project) forgets it.
 * - RequestReturnToMap: asks first ("Unsaved changes will be lost"), then returns. Used by File > Back to Map
 *   (UImGuiSystem) and the M key (not while typing in an ImGui field or while a popup is open).
 */
UCLASS()
class GAM300_API UStationBrowserSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

	// True in the station map level
	UFUNCTION(BlueprintPure, Category = "Station Browser")
	bool IsStationMap() const;

	UFUNCTION(BlueprintCallable, Category = "Station Browser")
	void OpenStation(const TSoftObjectPtr<UWorld>& Level);

	// True only in the station last opened from the map
	UFUNCTION(BlueprintPure, Category = "Station Browser")
	bool CanReturnToMap() const;

	UFUNCTION(BlueprintCallable, Category = "Station Browser")
	void ReturnToMap();

	// Shows the confirmation popup; its Back to map button calls ReturnToMap
	UFUNCTION(BlueprintCallable, Category = "Station Browser")
	void RequestReturnToMap();

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void ApplyStationList(UWorld& InWorld);
	void DrawMapHint();
	void DrawReturnToMapPopup();

	// The map the last station was opened from, and that station. Static, so they survive the level change; only
	// valid for the game instance that set them (StateOwner), so a new PIE session starts without them.
	static FString LastMapLevel;
	static FString LastStationLevel;
	static TWeakObjectPtr<const UGameInstance> StateOwner;

	bool bOpenReturnToMapPopup = false;
};
