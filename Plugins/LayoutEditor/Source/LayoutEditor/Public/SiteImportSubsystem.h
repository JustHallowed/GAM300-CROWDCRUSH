#pragma once

#include "CoreMinimal.h"
#include "FloorplanImage.h"
#include "Subsystems/WorldSubsystem.h"
#include "SiteImportSubsystem.generated.h"

class ULayoutEditorSystem;
class ULayoutUndoRedoSystem;

/**
 * Builds a station's walls from a floorplan picture (SiteImport plugin does the conversion) and places them as ordinary
 * Wall objects, so they can be edited, saved, copied and undone like hand-placed ones. Contains no ImGui code: the
 * Import Floorplan panel edits GetSettings() and calls these functions.
 *
 * The picture is kept in memory only while the level is open; the walls made from it are what the layout saves.
 */
UCLASS()
class LAYOUTEDITOR_API USiteImportSubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	/** Shows the Windows Open dialog for floorplans. Returns false if the user cancelled or it failed (OutError says why). */
	bool OpenFileDialog(FString& OutPath, FString& OutError) const;

	/** Reads the floorplan at Path, replacing the one loaded before. Keeps the previous one if it can't be read. */
	bool LoadFloorplan(const FString& Path, FString& OutError);

	/** Uses Image as the floorplan, under the name DisplayName (for the UI). For the tests, and the loader above. */
	void SetFloorplan(FGrayImage&& Image, const FString& DisplayName);

	bool HasFloorplan() const { return !Floorplan.IsEmpty(); }
	const FString& GetFloorplanName() const { return FloorplanName; }
	FIntPoint GetFloorplanSize() const { return FIntPoint(Floorplan.Width, Floorplan.Height); }

	/** The automatic threshold for the loaded floorplan (what Generate uses when the settings' Threshold is negative). */
	uint8 GetAutomaticThreshold() const { return AutomaticThreshold; }

	/** What Generate uses: the panel edits these. Kept for the session (later phases save them with the layout). */
	FFloorplanSettings& GetSettings() { return Settings; }

	/** The loaded plan's size in metres at the current scale: X along the world X axis (picture height), Y along Y (width). */
	FVector2D GetPlanSizeMetres() const { return SiteImport::GetPlanSizeMetres(Floorplan, Settings.MetresPerPixel); }

	/**
	 * Makes walls from the loaded floorplan and places them, replacing the generated walls still in the layout: one undo
	 * step either way. Refuses, changing nothing, if there's no floorplan, no wall comes out, the plan is over
	 * MaxPlanSizeMetres, or it would make more than MaxWalls walls. OutMessage describes the result for the UI.
	 */
	bool Generate(FString& OutMessage);

	/** Deletes the generated walls still in the layout (one undo step). Returns how many. */
	int32 ClearGenerated();

	/**
	 * The generated walls in the layout now: from every Generate, so walls brought back by undo or redo count too (they're
	 * new actors with the old undo ids). Ones the user deleted or undid don't.
	 */
	TArray<AActor*> GetGeneratedActors() const;

	/** GetGeneratedActors().Num() without building the array, for the panel's button every frame. */
	int32 GetGeneratedCount() const;

	/** More walls than this and Generate refuses: the settings are probably wrong (scale, threshold) and it would freeze. */
	static constexpr int32 MaxWalls = 10000;

	/** More than this and Generate still places them, but warns: navmesh rebuilds and saving get slow. */
	static constexpr int32 WarnWalls = 2000;

	/**
	 * A plan longer than this on a side is refused: the scale is wrong. The runtime navmesh only ever grows, so one plan
	 * kilometres wide would make every navmesh rebuild slow for the rest of the session.
	 */
	static constexpr double MaxPlanSizeMetres = 2000.0;

	/**
	 * The empty level's floor is this big (/Game/CrowdCrush/EmptyStationOpenWorldNoPartition, 300 x 300 m: update this if it
	 * changes); a larger plan is placed, with a warning that it goes past it.
	 */
	static constexpr double FloorSizeMetres = 300.0;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	ULayoutEditorSystem* GetLayout() const;
	ULayoutUndoRedoSystem* GetUndoRedo() const;

	FGrayImage Floorplan;
	FString FloorplanName;
	uint8 AutomaticThreshold = 0;
	FFloorplanSettings Settings;

	/**
	 * Undo ids (ULayoutUndoRedoSystem::GetObjectId) of every wall any Generate placed. Ids, not actors: undo and redo
	 * re-make walls as new actors with the same id. Ids of walls that are gone stay, as redo may bring them back
	 */
	TSet<int32> GeneratedIds;
};
