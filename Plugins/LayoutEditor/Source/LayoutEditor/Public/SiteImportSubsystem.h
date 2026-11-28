#pragma once

#include "CoreMinimal.h"
#include "DxfSource.h"
#include "FloorplanImage.h"
#include "Subsystems/WorldSubsystem.h"
#include "SiteImportSubsystem.generated.h"

class AFloorplanUnderlay;
class ULayoutEditorSystem;
class ULayoutUndoRedoSystem;

/**
 * Builds a station's walls from a floorplan, a picture or a DXF drawing (SiteImport plugin does the conversion), and
 * places them as ordinary Wall objects, so they can be edited, saved, copied and undone like hand-placed ones. Shows the
 * floorplan on the floor under them (AFloorplanUnderlay; a drawing as a picture made from its lines). Contains no ImGui
 * code (the Import Floorplan panel calls these) and no file code for layouts: FLayoutSaveLoad reads the floorplan,
 * settings and generated walls from here and saves them, next to the layout file.
 */
UCLASS()
class LAYOUTEDITOR_API USiteImportSubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	/** Shows the Windows Open dialog for floorplans. Returns false if the user cancelled or it failed (OutError says why). */
	bool OpenFileDialog(FString& OutPath, FString& OutError) const;

	/**
	 * Reads the floorplan at Path, a picture or a DXF drawing (by its extension), replacing the one loaded before. Keeps
	 * the previous one if it can't be read.
	 */
	bool LoadFloorplan(const FString& Path, FString& OutError);

	/**
	 * Uses Image as the floorplan and shows it on the floor. DisplayName is for the UI; SourceFile is the file it came
	 * from, copied when the layout is saved (empty: the picture is written as a PNG instead). For the tests and the loaders.
	 */
	void SetFloorplan(FGrayImage&& Image, const FString& DisplayName, const FString& SourceFile = FString());

	/**
	 * Uses a DXF drawing as the floorplan and shows its lines on the floor. SourceFile is the .dxf, copied when the layout
	 * is saved (a drawing without one can't be saved with a layout). InSettings: the drawing settings to use (a layout's);
	 * null keeps the current ones but uses the file's own units. Either way, no wall layers means this drawing's likely
	 * ones (SiteImport::GuessWallLayers), and no origin means the centre of its wall layers, fixed from then on.
	 */
	void SetDrawing(FDxfDrawing&& InDrawing, const FString& DisplayName, const FString& SourceFile, const FDxfSettings* InSettings = nullptr);

	/** Forgets the floorplan (and its file: the next save leaves it out) and takes it off the floor. The walls made from it stay. */
	void ClearFloorplan();

	bool HasFloorplan() const { return !Floorplan.IsEmpty(); }

	/** The floorplan is a DXF drawing (GetDrawing), not a picture. */
	bool IsDrawing() const { return bIsDrawing; }

	const FString& GetFloorplanName() const { return FloorplanName; }
	FIntPoint GetFloorplanSize() const { return FIntPoint(Floorplan.Width, Floorplan.Height); }

	/**
	 * The picture itself, or for a drawing the picture of it on the floor (empty if there's none), and the file it came
	 * from (empty if it was made in memory).
	 */
	const FGrayImage& GetFloorplan() const { return Floorplan; }
	const FString& GetSourceFile() const { return SourceFile; }

	/** The loaded drawing (empty unless IsDrawing). */
	const FDxfDrawing& GetDrawing() const { return Drawing; }

	/**
	 * What Generate uses for a drawing. Saved with the layout. SetDrawingSettings clamps them (FDxfSettings::Sanitize) and
	 * redraws the drawing on the floor when that changes it (SiteImport::ChangesDrawingPicture).
	 */
	const FDxfSettings& GetDrawingSettings() const { return DrawingSettings; }
	void SetDrawingSettings(const FDxfSettings& NewSettings);

	/**
	 * Puts the centre of the wall layers' lines at the world origin (FDxfSettings::Origin). A drawing's origin is fixed
	 * when it's opened, so changing the wall layers doesn't move it; this moves it, and walls generated again with it.
	 */
	void CentreDrawingOnWallLayers();

	/** Size of the drawing's wall layers in metres (SiteImport::GetDxfPlanSizeMetres, kept up to date): X along the world X axis, Y along Y. */
	FVector2D GetDrawingPlanSizeMetres() const { return DrawingPlanSize; }

	// --- Keep area: only walls inside it are made (a title block, tables, a legend beside the plan cut away)
	/**
	 * Sets the keep area to the rectangle with these two opposite corners on the floor (world, cm), stored in the
	 * floorplan's own coordinates (FFloorplanSettings::KeepArea, FDxfSettings::KeepArea), so it stays on the same part of
	 * it when the scale or wall layers change. False, changing nothing (the keep area there was stays), without a
	 * floorplan, for corners closer than MinKeepAreaCm or in a line, or for an area wholly off the picture (a drawing: off
	 * its wall lines, where no wall could come from). Opening
	 * another picture or drawing starts without one. Generate again for the walls.
	 */
	bool SetKeepAreaFromWorld(const FVector& CornerA, const FVector& CornerB);

	/** Back to the whole floorplan. */
	void ClearKeepArea();

	bool HasKeepArea() const;

	/** The keep area's four corners on the floor (world, cm, at the picture's height), to draw it. False if there's none. */
	bool GetKeepAreaWorldCorners(TArray<FVector>& OutCorners) const;

	/** Two clicks closer than this (cm) aren't an area. */
	static constexpr double MinKeepAreaCm = 10.0;

	/**
	 * A layout's saved picture or drawing that couldn't be read (damaged, too large): nothing is shown, but the file is
	 * remembered as the source, so saving the layout keeps it instead of dropping it. Opening another floorplan or
	 * ClearFloorplan forgets it.
	 */
	void KeepUnreadableFloorplan(const FString& Path);

	/** The automatic threshold for the loaded floorplan (what Generate uses when the settings' Threshold is negative). */
	uint8 GetAutomaticThreshold() const { return AutomaticThreshold; }

	/** What Generate uses. Saved with the layout. SetSettings clamps them (FFloorplanSettings::Sanitize) and resizes the picture to the scale. */
	const FFloorplanSettings& GetSettings() const { return Settings; }
	void SetSettings(const FFloorplanSettings& NewSettings);

	/**
	 * The loaded floorplan's size on the floor in metres: X along the world X axis (picture height), Y along Y (width). A
	 * picture's at the current scale; a drawing's picture with its margin.
	 */
	FVector2D GetPlanSizeMetres() const { return SiteImport::GetPlanSizeMetres(Floorplan, bIsDrawing ? DrawingMetresPerPixel : Settings.MetresPerPixel); }

	/** The direction the loaded plan's walls run in (SiteImport::FindWallAngle with the current threshold and invert), in degrees. */
	double DetectWallAngle() const;

	// --- The picture on the floor
	/** Shows or hides the picture (it's kept either way). */
	void SetShowPicture(bool bShow);
	bool IsShowingPicture() const { return bShowPicture; }

	/** 0 invisible .. 1 opaque. */
	void SetPictureOpacity(float Opacity);
	float GetPictureOpacity() const { return PictureOpacity; }

	/** Opacity of a newly opened picture. */
	static constexpr float DefaultPictureOpacity = 0.5f;

	/** The actor showing the picture (hidden while IsShowingPicture is false), or null when there's no picture. */
	AFloorplanUnderlay* GetUnderlay() const { return Underlay; }

	// --- Measuring the scale on the picture
	/** How many of the picture's pixels lie between two points on the floor (their distance on X and Y), at the current scale. */
	double GetPixelsBetween(const FVector& From, const FVector& To) const;

	/** Sets the scale so that Pixels pixels are Metres long. False, changing nothing, if either isn't positive or the result is out of range. */
	bool SetScaleFromMeasurement(double Pixels, double Metres);

	/** Smallest and largest metres per pixel the panel and SetScaleFromMeasurement accept. */
	static constexpr double MinMetresPerPixel = 0.0005;
	static constexpr double MaxMetresPerPixel = 10.0;

	// --- Walls
	/**
	 * Makes walls from the loaded floorplan (picture or drawing) and places them, replacing the generated walls still in
	 * the layout: one undo step either way. Refuses, changing nothing, if there's no floorplan, no wall comes out, the plan
	 * is over MaxPlanSizeMetres, or it would make more than MaxWalls walls. OutMessage describes the result for the UI.
	 */
	bool Generate(FString& OutMessage);

	/** Deletes the generated walls still in the layout (one undo step). Returns how many. */
	int32 ClearGenerated();

	/**
	 * The generated walls in the layout now: from every Generate, so walls brought back by undo or redo count too (they're
	 * new actors with the old undo ids), and walls loaded from a layout as generated ones. Ones the user deleted or undid don't.
	 */
	TArray<AActor*> GetGeneratedActors() const;

	/** GetGeneratedActors().Num() without building the array, for the panel's button every frame. */
	int32 GetGeneratedCount() const;

	/** Counts these walls as generated, so Generate and Clear replace them: walls loaded from a layout that saved them as such. */
	void MarkGenerated(TConstArrayView<AActor*> Walls);

	// --- Limits
	/** More walls than this and Generate refuses: the settings are probably wrong (scale, threshold) and it would freeze. */
	static constexpr int32 MaxWalls = 10000;

	/** More than this and Generate still places them, but warns: navmesh rebuilds and saving get slow. */
	static constexpr int32 WarnWalls = 2000;

	/**
	 * A plan longer than this on a side is refused: the scale is wrong. The runtime navmesh only ever grows, so one plan
	 * kilometres wide would make every navmesh rebuild slow for the rest of the session.
	 */
	static constexpr double MaxPlanSizeMetres = 2000.0;

	/** A drawing whose wall layers are smaller than this is refused: its units are wrong (metres read as mm). */
	static constexpr double MinDrawingSizeMetres = 2.0;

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

	// Tells undo the layout has changed (for the unsaved-changes prompts)
	void MarkLayoutChanged() const;

	/** Puts the current picture on the floor (spawning the actor if needed, uploading the picture), or removes the actor if there's no picture. */
	void RebuildUnderlay();

	/** Makes the picture on the floor match the scale, opacity and shown. Cheap when nothing changed. */
	void UpdateUnderlay();

	/** Draws the drawing's lines into Floorplan (SiteImport::RasterizeDxf), measures its plan size, and puts it on the floor. */
	void RasterizeDrawing();

	/**
	 * A point on the floor (world, cm) in the floorplan's own coordinates, and back: a picture's fractions (X right, Y
	 * down) at the current scale, a drawing's units about its origin. SourceToWorld gives the picture's height as Z
	 */
	FVector2D WorldToSource(const FVector& World) const;
	FVector SourceToWorld(const FVector2D& Source) const;

	/** The keep area of the floorplan there is (the picture's or the drawing's settings), and setting it: sanitised on a
	 * copy first, so false, changing nothing, if it isn't an area on the floorplan. An invalid box clears it */
	const FBox2D& GetKeepArea() const;
	bool SetKeepArea(const FBox2D& Area);

	/**
	 * Replaces the generated walls with Walls in one undo step (checks done: there are some, no more than MaxWalls).
	 * OutRemoved: generated walls taken away. Returns how many were placed.
	 */
	int32 PlaceWalls(const TArray<FWallBox>& Walls, int32 WallType, const FVector& DefaultSize, int32& OutRemoved);

	FGrayImage Floorplan;
	FString FloorplanName;
	FString SourceFile;
	uint8 AutomaticThreshold = 0;
	FFloorplanSettings Settings;

	bool bIsDrawing = false;
	FDxfDrawing Drawing;
	FDxfSettings DrawingSettings;

	/** Scale of the drawing's picture on the floor (RasterizeDxf) */
	double DrawingMetresPerPixel = 0.0;

	/** GetDrawingPlanSizeMetres: measured over every line when the drawing or its wall layers or units change, not every frame */
	FVector2D DrawingPlanSize = FVector2D::ZeroVector;

	bool bShowPicture = true;
	float PictureOpacity = DefaultPictureOpacity;

	UPROPERTY(Transient)
	TObjectPtr<AFloorplanUnderlay> Underlay;

	/**
	 * Undo ids (ULayoutUndoRedoSystem::GetObjectId) of every wall any Generate placed. Ids, not actors: undo and redo
	 * re-make walls as new actors with the same id. Ids of walls that are gone stay, as redo may bring them back
	 */
	TSet<int32> GeneratedIds;
};
