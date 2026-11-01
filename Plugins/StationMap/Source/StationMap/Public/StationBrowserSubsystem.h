// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "StationBrowserSubsystem.generated.h"

class UGameInstance;

/**
 * Opens a station by the name of its layout in WorldContext's game instance; gives the level it opens (package name),
 * or false with the reason if it can't.
 */
DECLARE_DELEGATE_RetVal_FourParams(bool, FOpenStationHandler, const UObject* /*WorldContext*/, const FString& /*StationName*/, FString& /*OutMapPath*/, FString& /*OutError*/);

/**
 * Moves between the station map and the stations.
 * - On the map (game mode AStationBrowserGameMode): draws a short how-to hint and a Back to menu button, and
 *   applies the station list (UStationMapSettings): updates the marker placed on each listed building, or spawns one.
 * - OpenStation: opens a station's simulation (through OpenStationHandler) and remembers the map.
 * - ReturnToMap: opens the remembered map. Only in the station opened from the map: any level opened after it (the
 *   start menu, a project) forgets it, except the station opened again (NotifyStationReopening).
 * - RequestReturnToMap: asks first ("Unsaved changes will be lost"), then returns. Used by File > Back to Map
 *   (UImGuiSystem) and the M key (not while typing in an ImGui field or while a popup is open).
 */
UCLASS()
class STATIONMAP_API UStationBrowserSubsystem : public UTickableWorldSubsystem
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

	/** Opens the station whose layout is StationName (UStationMapSettings) */
	UFUNCTION(BlueprintCallable, Category = "Station Browser")
	void OpenStation(const FString& StationName);

	/**
	 * What OpenStation calls to open a station: bound by UProjectSystem, which owns stations and their layouts. A
	 * delegate so this code doesn't include the layout editor's (LayoutEditor depends on StationMap, not the reverse).
	 */
	static FOpenStationHandler OpenStationHandler;

	/** The station World is about to be opened again (e.g. Revert to team layout): the new world keeps Back to Map if World had it */
	static void NotifyStationReopening(const UWorld* World);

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

	// The map the last station was opened from, and the station's world: the first world of the station's level
	// (StationLevel) to begin play after OpenStation. Every station shares the empty level, so the level alone can't
	// tell. Static, so they survive the level change; only valid for the game instance that set them (StateOwner), so
	// a new PIE session starts without them.
	static FString LastMapLevel;
	static FString StationLevel;
	static bool bStationOpening;
	static TWeakObjectPtr<const UWorld> StationWorld;
	static TWeakObjectPtr<const UGameInstance> StateOwner;

	bool bOpenReturnToMapPopup = false;

	/** Why the last click on a station didn't open it, shown in the map's hint. Empty if it did. */
	FString OpenStationError;
};
