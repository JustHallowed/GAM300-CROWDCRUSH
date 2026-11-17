#pragma once

#include "CoreMinimal.h"
#include "FloorplanImage.h"
#include "Subsystems/WorldSubsystem.h"
#include "SiteImportSubsystem.generated.h"

class AFloorplanUnderlay;
class ULayoutEditorSystem;
class ULayoutUndoRedoSystem;

/**
 * Builds a station's walls from a floorplan picture (SiteImport plugin does the conversion) and places them as ordinary
 * Wall objects, so they can be edited, saved, copied and undone like hand-placed ones. Shows the picture on the floor
 * under them (AFloorplanUnderlay). Contains no ImGui code (the Import Floorplan panel calls these) and no file code for
 * layouts: FLayoutSaveLoad reads the picture, settings and generated walls from here and saves them, next to the layout file.
 */
UCLASS()
class LAYOUTEDITOR_API USiteImportSubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	/** Shows the Windows Open dialog for floorplans. Returns false if the user cancelled or it failed (OutError says why). */
	bool OpenFileDialog(FString& OutPath, FString& OutError) const;

	/** Reads the floorplan at Path, replacing the one loaded before. Keeps the previous one if it can't be read. */
	bool LoadFloorplan(const FString& Path, FString& OutError);

	/**
	 * Uses Image as the floorplan and shows it on the floor. DisplayName is for the UI; SourceFile is the file it came
	 * from, copied when the layout is saved (empty: the picture is written as a PNG instead). For the tests and the loaders.
	 */
	void SetFloorplan(FGrayImage&& Image, const FString& DisplayName, const FString& SourceFile = FString());

	/** Forgets the picture (and its file: the next save leaves it out) and takes it off the floor. The walls made from it stay. */
	void ClearFloorplan();

	bool HasFloorplan() const { return !Floorplan.IsEmpty(); }
	const FString& GetFloorplanName() const { return FloorplanName; }
	FIntPoint GetFloorplanSize() const { return FIntPoint(Floorplan.Width, Floorplan.Height); }

	/** The picture itself (empty if there's none), and the file it came from (empty if it was made in memory). */
	const FGrayImage& GetFloorplan() const { return Floorplan; }
	const FString& GetSourceFile() const { return SourceFile; }

	/**
	 * A layout's saved picture that couldn't be read (damaged, too large): nothing is shown, but the file is remembered as
	 * the source, so saving the layout keeps it instead of dropping it. Opening another picture or ClearFloorplan forgets it.
	 */
	void KeepUnreadablePicture(const FString& Path);

	/** The automatic threshold for the loaded floorplan (what Generate uses when the settings' Threshold is negative). */
	uint8 GetAutomaticThreshold() const { return AutomaticThreshold; }

	/** What Generate uses. Saved with the layout. SetSettings clamps them (FFloorplanSettings::Sanitize) and resizes the picture to the scale. */
	const FFloorplanSettings& GetSettings() const { return Settings; }
	void SetSettings(const FFloorplanSettings& NewSettings);

	/** The loaded plan's size in metres at the current scale: X along the world X axis (picture height), Y along Y (width). */
	FVector2D GetPlanSizeMetres() const { return SiteImport::GetPlanSizeMetres(Floorplan, Settings.MetresPerPixel); }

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
	 * Makes walls from the loaded floorplan and places them, replacing the generated walls still in the layout: one undo
	 * step either way. Refuses, changing nothing, if there's no floorplan, no wall comes out, the plan is over
	 * MaxPlanSizeMetres, or it would make more than MaxWalls walls. OutMessage describes the result for the UI.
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

	/** Puts the current picture on the floor (spawning the actor if needed, uploading the picture), or removes the actor if there's no picture. */
	void RebuildUnderlay();

	/** Makes the picture on the floor match the scale, opacity and shown. Cheap when nothing changed. */
	void UpdateUnderlay();

	FGrayImage Floorplan;
	FString FloorplanName;
	FString SourceFile;
	uint8 AutomaticThreshold = 0;
	FFloorplanSettings Settings;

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
