#include "SiteImportSubsystem.h"

#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FileDialogs.h"
#include "FloorplanUnderlay.h"
#include "LayoutEditorSystem.h"
#include "LayoutUndoRedoSystem.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogSiteImport, Log, All);

namespace {
	/**
	 * What a settings struct's walls depend on, for telling a change that the preview must follow from one it needn't (an
	 * area renamed, a side view added or moved): the settings with the areas reduced to the import area's box (no name),
	 * and whether there are areas without a top view (Generate refuses then)
	 */
	template <typename SettingsType>
	SettingsType GetBuildKey(const SettingsType& Settings) {
		constexpr int32 AreasButNoTop = INDEX_NONE - 1;
		SettingsType Key = Settings;
		Key.Areas.Reset();
		if (Settings.Areas.IsValidIndex(Settings.ImportArea)) {
			FImportArea Imported;
			Imported.Box = Settings.Areas[Settings.ImportArea].Box;
			Key.Areas.Add(Imported);
			Key.ImportArea = 0;
		} else {
			Key.ImportArea = Settings.Areas.IsEmpty() ? INDEX_NONE : AreasButNoTop;
		}
		return Key;
	}

	/** The refusal when areas are marked but none is a top view, or empty */
	FString NoTopAreaMessage(const TArray<FImportArea>& Areas, int32 ImportArea) {
		return SiteImport::HasAreasButNoTop(Areas, ImportArea) ? FString(TEXT("Mark the plan to make walls from as a Top view (Choose areas)")) : FString();
	}

	/** Walls from a picture (SiteImport::BuildWallsFromImage). False, with OutMessage, if they can't or shouldn't be placed */
	bool BuildPictureWalls(const FGrayImage& Picture, const FFloorplanSettings& Settings, const FVector2D& PlanSize, FString& OutMessage, FSiteImportWalls& Out) {
		OutMessage = NoTopAreaMessage(Settings.Areas, Settings.ImportArea);
		if (!OutMessage.IsEmpty()) {
			return false;
		}
		if (PlanSize.GetMax() > USiteImportSubsystem::MaxPlanSizeMetres) {
			OutMessage = FString::Printf(TEXT("At %.4f m per pixel the plan is %.0f x %.0f m (at most %.0f m): check the scale"),
				Settings.MetresPerPixel, PlanSize.Y, PlanSize.X, USiteImportSubsystem::MaxPlanSizeMetres);
			return false;
		}
		// Walls thinner than a block can be are snapped to it at their first edit: don't make them
		FFloorplanSettings Used = Settings;
		Used.CellSize = FMath::Max(Used.CellSize, ULayoutEditorSystem::MinBlockSize);
		FFloorplanResult Result = SiteImport::BuildWallsFromImage(Picture, Used, USiteImportSubsystem::MaxWalls);
		if (Result.bTooManyWalls) {
			OutMessage = FString::Printf(TEXT("That would make more than %d walls: check the scale and threshold, or raise Ignore marks or Grid cell"),
				USiteImportSubsystem::MaxWalls);
			return false;
		}
		if (Result.Walls.IsEmpty()) {
			OutMessage = Settings.KeepArea.bIsValid ? FString::Printf(TEXT("No walls inside the %s: draw it again, or press Whole floorplan"), SiteImport::GetKeepAreaName(Settings.Areas))
				: FString(TEXT("No walls found: try another threshold, or Light walls on dark"));
			return false;
		}
		Out.Walls = MoveTemp(Result.Walls);
		Out.PlanSize = Result.PlanSizeMetres;
		Out.Summary = FString::Printf(TEXT("on a %.0f x %.0f m plan (threshold %d, %d marks ignored, gaps up to %.2f m filled%s%s)"),
			Out.PlanSize.Y, Out.PlanSize.X, Result.Threshold, Result.MarksRemoved, Result.GapWidthFilled,
			Result.ThinLineWidth > 0.0 ? *FString::Printf(TEXT(", lines under %.2f m ignored"), Result.ThinLineWidth)
				: (Settings.MinLineThickness > 0.0 ? TEXT(", Ignore lines thinner than is too fine for this picture's pixels: no lines ignored") : TEXT("")),
			Settings.KeepArea.bIsValid ? *FString::Printf(TEXT(", inside the %s"), SiteImport::GetKeepAreaName(Settings.Areas)) : TEXT(""));
		Out.FewerWallsHint = TEXT("a coarser grid cell or larger Ignore marks gives fewer");
		Out.ScaleSetting = TEXT("scale");
		return true;
	}

	/** Walls from a DXF drawing (SiteImport::BuildWallsFromDxf). False, with OutMessage, if they can't or shouldn't be placed */
	bool BuildDrawingWalls(const FDxfDrawing& Drawing, const FDxfSettings& Settings, FString& OutMessage, FSiteImportWalls& Out) {
		OutMessage = NoTopAreaMessage(Settings.Areas, Settings.ImportArea);
		if (!OutMessage.IsEmpty()) {
			return false;
		}
		// Before the size checks: no wall line in the keep area has no size, and isn't a units problem
		if (Settings.KeepArea.bIsValid && !SiteImport::GetDxfPlanBounds(Drawing, Settings).bIsValid) {
			OutMessage = FString::Printf(TEXT("No wall lines inside the %s: draw it again, tick its wall layers, or press Whole floorplan"), SiteImport::GetKeepAreaName(Settings.Areas));
			return false;
		}
		const FVector2D PlanSize = SiteImport::GetDxfPlanSizeMetres(Drawing, Settings);
		const FString Units = SiteImport::GetUnitsName(SiteImport::GetEffectiveUnits(Drawing, Settings));
		if (PlanSize.GetMax() > USiteImportSubsystem::MaxPlanSizeMetres) {
			OutMessage = FString::Printf(TEXT("The wall layers cover %.0f x %.0f m (units: %s; at most %.0f m): check the units, or a stray line far away on those layers"),
				PlanSize.Y, PlanSize.X, *Units, USiteImportSubsystem::MaxPlanSizeMetres);
			return false;
		}
		// The drawing's own (0, 0) can be far from its plan (a national grid's): the walls would be placed kilometres out,
		// and the runtime navmesh would stretch to them
		const double Reach = SiteImport::GetDxfReachMetres(Drawing, Settings);
		if (Reach > USiteImportSubsystem::MaxPlanSizeMetres) {
			OutMessage = FString::Printf(TEXT("The walls would be %.1f km from the world centre (at most %.0f m): %s"), Reach / 1000.0,
				USiteImportSubsystem::MaxPlanSizeMetres, Settings.bUseDrawingOrigin ? TEXT("untick Use the drawing's own (0, 0)")
				: TEXT("press Centre on the wall layers"));
			return false;
		}
		Out.ReachMetres = Reach;
		if (PlanSize.GetMax() < USiteImportSubsystem::MinDrawingSizeMetres) {
			OutMessage = FString::Printf(TEXT("The wall layers cover only %.2f x %.2f m (units: %s): check the units (a drawing in metres read as mm is 1000 times too small)"),
				PlanSize.Y, PlanSize.X, *Units);
			return false;
		}
		// Walls thinner than a block can be are snapped to it at their first edit: don't make them
		FDxfResult Result = SiteImport::BuildWallsFromDxf(Drawing, Settings, USiteImportSubsystem::MaxWalls, ULayoutEditorSystem::MinBlockSize);
		if (Result.bTooDense) {
			OutMessage = TEXT("The wall layers' lines are too dense to compare: tick only the wall layers (not hatching), or check the units");
			return false;
		}
		if (Result.bTooManyWalls) {
			OutMessage = FString::Printf(TEXT("That would make more than %d walls: tick only the wall layers, or raise Ignore lines shorter than"),
				USiteImportSubsystem::MaxWalls);
			return false;
		}
		if (Result.Walls.IsEmpty()) {
			OutMessage = Settings.KeepArea.bIsValid ? FString::Printf(TEXT("No walls inside the %s: draw it again, or press Whole floorplan"), SiteImport::GetKeepAreaName(Settings.Areas))
				: FString(TEXT("No walls found: tick the layers the walls are drawn on"));
			return false;
		}
		Out.Walls = MoveTemp(Result.Walls);
		Out.PlanSize = PlanSize;
		Out.Summary = FString::Printf(TEXT("on a %.0f x %.0f m plan (%d from pairs of lines, %d from single lines%s%s)"),
			PlanSize.Y, PlanSize.X, Result.PairedWalls, Result.SingleLineWalls,
			Settings.ExcludedBlocks.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", %d blocks left out"), Settings.ExcludedBlocks.Num()),
			Settings.KeepArea.bIsValid ? *FString::Printf(TEXT(", inside the %s"), SiteImport::GetKeepAreaName(Settings.Areas)) : TEXT(""));
		Out.FewerWallsHint = TEXT("untick layers that aren't walls");
		Out.ScaleSetting = TEXT("units");
		return true;
	}

	/** The end of Generate's message: what was replaced, and warnings */
	void AppendPlacementNotes(FString& Message, const FSiteImportWalls& Built, int32 Placed, int32 Removed) {
		if (Removed > 0) {
			Message += FString::Printf(TEXT(", replacing %d"), Removed);
		}
		if (Placed > USiteImportSubsystem::WarnWalls) {
			Message += FString::Printf(TEXT(". That's a lot of walls: %s"), Built.FewerWallsHint);
		}
		if (Built.ReachMetres > USiteImportSubsystem::FloorSizeMetres * 0.5) {
			Message += FString::Printf(TEXT(". Walls reach %.0f m from the world centre, past the %.0f m floor: check the world centre"), Built.ReachMetres,
				USiteImportSubsystem::FloorSizeMetres);
		} else if (Built.PlanSize.GetMax() > USiteImportSubsystem::FloorSizeMetres) {
			Message += FString::Printf(TEXT(". The plan is larger than the %.0f m floor: check the %s"), USiteImportSubsystem::FloorSizeMetres, Built.ScaleSetting);
		}
		if (Placed < Built.Walls.Num()) {
			Message += FString::Printf(TEXT(". %d couldn't be placed"), Built.Walls.Num() - Placed);
		}
	}
}

bool USiteImportSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

ULayoutEditorSystem* USiteImportSubsystem::GetLayout() const {
	return GetWorld() ? GetWorld()->GetSubsystem<ULayoutEditorSystem>() : nullptr;
}

ULayoutUndoRedoSystem* USiteImportSubsystem::GetUndoRedo() const {
	return GetWorld() ? GetWorld()->GetSubsystem<ULayoutUndoRedoSystem>() : nullptr;
}

bool USiteImportSubsystem::OpenFileDialog(FString& OutPath, FString& OutError) const {
	// The extensions SiteImport::CheckFloorplanFile reads; "All files" lets a PDF or DWG through, so LoadFloorplan can
	// say what to do with it
	return FileDialogs::OpenFile(GetWorld(), TEXT("Open floorplan"),
		TEXT("Floorplans (*.png, *.jpg, *.bmp, *.dxf)\0*.png;*.jpg;*.jpeg;*.bmp;*.dxf\0All files (*.*)\0*.*\0"), FString(), OutPath, OutError);
}

bool USiteImportSubsystem::LoadFloorplan(const FString& Path, FString& OutError) {
	const FString FullPath = FPaths::ConvertRelativePathToFull(Path);
	if (SiteImport::IsDxfFile(Path)) {
		const double StartTime = FPlatformTime::Seconds();
		FDxfDrawing NewDrawing;
		if (!SiteImport::LoadDxf(Path, NewDrawing, OutError)) {
			return false;
		}
		SetDrawing(MoveTemp(NewDrawing), FPaths::GetCleanFilename(Path), FullPath);
		UE_LOG(LogSiteImport, Log, TEXT("Drawing %s: %d lines on %d layers, units %s, %d entities skipped (%.0f ms)"), *Path, Drawing.Segments.Num(),
			Drawing.Layers.Num(), *SiteImport::GetUnitsName(Drawing.FileUnits), Drawing.EntitiesSkipped, (FPlatformTime::Seconds() - StartTime) * 1000.0);
		return true;
	}
	FGrayImage Image;
	if (!SiteImport::LoadGrayImage(Path, Image, OutError)) {
		return false;
	}
	SetFloorplan(MoveTemp(Image), FPaths::GetCleanFilename(Path), FullPath);
	// The keep area and areas were in the last picture's fractions: a new picture is all kept. (Not in SetFloorplan, which loading a
	// layout calls after applying its saved settings.) The other settings carry over, like the scale
	FFloorplanSettings Kept = Settings;
	Kept.KeepArea = FBox2D(ForceInit);
	Kept.Areas.Reset();
	Kept.ImportArea = INDEX_NONE;
	SetSettings(Kept);
	UE_LOG(LogSiteImport, Log, TEXT("Floorplan %s: %d x %d px, automatic threshold %d"), *Path, Floorplan.Width, Floorplan.Height, AutomaticThreshold);
	return true;
}

void USiteImportSubsystem::SetFloorplan(FGrayImage&& Image, const FString& DisplayName, const FString& InSourceFile) {
	bIsDrawing = false;
	Drawing = FDxfDrawing();
	Floorplan = MoveTemp(Image);
	FloorplanName = DisplayName;
	SourceFile = InSourceFile;
	AutomaticThreshold = SiteImport::FindThreshold(Floorplan);
	RebuildUnderlay();
	RebuildOverview();
	MarkPreviewDirty();
	++FloorplanRevision;
}

void USiteImportSubsystem::SetDrawing(FDxfDrawing&& InDrawing, const FString& DisplayName, const FString& InSourceFile, const FDxfSettings* InSettings) {
	bIsDrawing = true;
	Drawing = MoveTemp(InDrawing);
	FloorplanName = DisplayName;
	SourceFile = InSourceFile;
	AutomaticThreshold = 0;
	// A layout re-saved by a build without drawings drops these settings: they come back as defaults, without an origin
	const bool bSettingsDropped = InSettings && !InSettings->bHasOrigin;
	if (InSettings) {
		DrawingSettings = *InSettings;
	} else {
		// A new drawing: its own units, all of it kept
		DrawingSettings.Units = -1;
		DrawingSettings.WallLayers.Reset();
		DrawingSettings.bHasOrigin = false;
		DrawingSettings.bUseDrawingOrigin = false;
		DrawingSettings.KeepArea = FBox2D(ForceInit);
		DrawingSettings.Areas.Reset();
		DrawingSettings.ImportArea = INDEX_NONE;
	}
	// New or dropped: its likely door and furniture blocks left out, its likely wall layers, and its origin fixed on them,
	// so ticking layers later doesn't move the plan
	if (!InSettings || bSettingsDropped) {
		DrawingSettings.ExcludedBlocks = SiteImport::GuessExcludedBlocks(Drawing);
	}
	if (DrawingSettings.WallLayers.IsEmpty()) {
		DrawingSettings.WallLayers = SiteImport::GuessWallLayers(Drawing);
	}
	if (!DrawingSettings.bHasOrigin) {
		DrawingSettings.Origin = SiteImport::GetDxfWallLayersCentre(Drawing, DrawingSettings);
		DrawingSettings.bHasOrigin = true;
	}
	DrawingSettings.Sanitize();
	RasterizeDrawing();
	RebuildOverview();
	MarkPreviewDirty();
	++FloorplanRevision;
}

void USiteImportSubsystem::SetDrawingSettings(const FDxfSettings& NewSettings) {
	FDxfSettings Sanitized = NewSettings;
	Sanitized.Sanitize();
	const bool bRedraw = SiteImport::ChangesDrawingPicture(DrawingSettings, Sanitized);
	const bool bChanged = !(GetBuildKey(Sanitized) == GetBuildKey(DrawingSettings));
	DrawingSettings = MoveTemp(Sanitized);
	if (bIsDrawing && bRedraw) {
		RasterizeDrawing();
	}
	if (bChanged) {
		MarkPreviewDirty();
	}
}

void USiteImportSubsystem::CentreDrawingOnWallLayers() {
	FDxfSettings Centred = DrawingSettings;
	Centred.bUseDrawingOrigin = false;
	// With areas, the import area's wall lines (the button asks for the walls' middle; choosing an area uses its box's,
	// which ticking layers doesn't move): the other plans and sections beside it would pull the middle off it
	const FBox2D ImportBounds = SiteImport::GetDxfPlanBounds(Drawing, Centred);
	Centred.Origin = !Centred.Areas.IsEmpty() && ImportBounds.bIsValid ? ImportBounds.GetCenter() : SiteImport::GetDxfWallLayersCentre(Drawing, Centred);
	Centred.bHasOrigin = true;
	SetDrawingSettings(Centred);
}

void USiteImportSubsystem::SetUseDrawingOrigin(bool bUse) {
	if (!bUse) {
		if (DrawingSettings.bUseDrawingOrigin) {
			CentreDrawingOnWallLayers();
		}
		return;
	}
	FDxfSettings OwnOrigin = DrawingSettings;
	OwnOrigin.bUseDrawingOrigin = true;	// Sanitize sets the origin to (0, 0)
	SetDrawingSettings(OwnOrigin);
}

bool USiteImportSubsystem::SetKeepAreaFromWorld(const FVector& CornerA, const FVector& CornerB) {
	if (!HasFloorplan() || FVector::Dist2D(CornerA, CornerB) < MinKeepAreaCm) {
		return false;
	}
	FBox2D Area(ForceInit);
	Area += WorldToSource(CornerA);
	Area += WorldToSource(CornerB);
	return SetKeepArea(Area);
}

void USiteImportSubsystem::ClearKeepArea() {
	SetKeepArea(FBox2D(ForceInit));
}

bool USiteImportSubsystem::HasKeepArea() const {
	return HasFloorplan() && GetKeepArea().bIsValid;
}

const FBox2D& USiteImportSubsystem::GetKeepArea() const {
	return bIsDrawing ? DrawingSettings.KeepArea : Settings.KeepArea;
}

bool USiteImportSubsystem::SetKeepArea(const FBox2D& Area) {
	// With areas marked, the keep area is the import area: drawing it on the floor moves that one (or adds a top view),
	// and clearing it (the panel's Whole floorplan) removes them all
	if (!Area.bIsValid && !GetAreas().IsEmpty()) {
		ClearAreas();
		return true;
	}
	// Checked on a copy without areas (which would set the keep area themselves), so an area that isn't one (a line,
	// wholly off the floorplan) leaves the one there was
	FBox2D Checked;
	if (bIsDrawing) {
		FDxfSettings NewSettings = DrawingSettings;
		NewSettings.Areas.Reset();
		NewSettings.KeepArea = Area;
		NewSettings.Sanitize();
		const bool bOnDrawing = NewSettings.KeepArea.bIsValid && NewSettings.KeepArea.Intersect(SiteImport::GetDxfPlanBounds(Drawing, DrawingSettings, false));
		if (Area.bIsValid && !bOnDrawing) {
			return false;
		}
		Checked = NewSettings.KeepArea;
		if (GetAreas().IsEmpty()) {
			SetDrawingSettings(NewSettings);
			return true;
		}
	} else {
		FFloorplanSettings NewSettings = Settings;
		NewSettings.Areas.Reset();
		NewSettings.KeepArea = Area;
		NewSettings.Sanitize();
		if (Area.bIsValid && !NewSettings.KeepArea.bIsValid) {
			return false;
		}
		Checked = NewSettings.KeepArea;
		if (GetAreas().IsEmpty()) {
			SetSettings(NewSettings);
			return true;
		}
	}
	if (GetAreas().IsValidIndex(GetImportArea())) {
		FImportArea Moved = GetAreas()[GetImportArea()];
		Moved.Box = Checked;
		return SetArea(GetImportArea(), Moved);
	}
	return AddArea(Checked.Min, Checked.Max, EImportAreaKind::Top) != INDEX_NONE;
}

const TArray<FImportArea>& USiteImportSubsystem::GetAreas() const {
	return bIsDrawing ? DrawingSettings.Areas : Settings.Areas;
}

int32 USiteImportSubsystem::GetImportArea() const {
	return bIsDrawing ? DrawingSettings.ImportArea : Settings.ImportArea;
}

void USiteImportSubsystem::EditAreas(TFunctionRef<void(TArray<FImportArea>& Areas, int32& ImportArea)> Edit) {
	// Without areas, sanitising leaves the keep area alone (an older keep area): when the last area goes, the import
	// area's box mustn't stay behind as one
	auto ApplyEdit = [&Edit](auto& NewSettings, bool bHadAreas) {
		Edit(NewSettings.Areas, NewSettings.ImportArea);
		if (bHadAreas && NewSettings.Areas.IsEmpty()) {
			NewSettings.KeepArea = FBox2D(ForceInit);
		}
	};
	if (!bIsDrawing) {
		FFloorplanSettings NewSettings = Settings;
		ApplyEdit(NewSettings, !Settings.Areas.IsEmpty());
		SetSettings(NewSettings);	// a picture keeps its centre, as with a keep area
		return;
	}
	FDxfSettings NewSettings = DrawingSettings;
	ApplyEdit(NewSettings, !DrawingSettings.Areas.IsEmpty());
	FDxfSettings Sanitized = NewSettings;
	Sanitized.Sanitize();
	const FVector2D Origin = SiteImport::GetDxfOrigin(Drawing, DrawingSettings);
	if (DrawingSettings.bUseDrawingOrigin) {
		// The drawing's own (0, 0) was chosen: areas never move it
	} else if (Sanitized.Areas.IsEmpty() && !DrawingSettings.Areas.IsEmpty()) {
		// Back to the whole drawing: centred on its wall layers again, as when it was opened
		NewSettings.Origin = SiteImport::GetDxfWallLayersCentre(Drawing, Sanitized);
		NewSettings.bHasOrigin = true;
	} else if (!Sanitized.Areas.IsEmpty() && Sanitized.KeepArea.bIsValid && !Sanitized.KeepArea.IsInsideOrOn(Origin)) {
		// An import area away from the origin goes in the middle of the floor, which shows only it, centred on the
		// origin. Its box's middle, not its wall lines', so ticking layers doesn't move it; an import area moved or
		// resized but still round the origin keeps it, so the walls don't shift against what was placed by hand
		NewSettings.Origin = Sanitized.KeepArea.GetCenter();
		NewSettings.bHasOrigin = true;
	}
	SetDrawingSettings(NewSettings);
}

bool USiteImportSubsystem::KeepsEveryArea(TFunctionRef<void(TArray<FImportArea>& Areas, int32& ImportArea)> Edit) const {
	auto Check = [&Edit](auto Copy) {
		const int32 Expected = Copy.Areas.Num();
		Edit(Copy.Areas, Copy.ImportArea);
		const int32 Edited = Copy.Areas.Num();
		Copy.Sanitize();
		return Edited >= Expected && Copy.Areas.Num() == Edited;
	};
	return bIsDrawing ? Check(DrawingSettings) : Check(Settings);
}

int32 USiteImportSubsystem::AddArea(const FVector2D& CornerA, const FVector2D& CornerB, EImportAreaKind Kind, const FString& Name) {
	const int32 Before = GetAreas().Num();
	if (!HasFloorplan() || Before >= SiteImport::MaxImportAreas) {
		return INDEX_NONE;
	}
	FImportArea Area;
	Area.Box += CornerA;
	Area.Box += CornerB;
	Area.Kind = Kind;
	Area.Name = Name;
	if (Area.Name.IsEmpty()) {
		// The first number no area has yet: "Plan 2" after Plan 1 was removed and Plan 2 kept is "Plan 1"
		const TCHAR* Word = Kind == EImportAreaKind::Side ? TEXT("Section") : TEXT("Plan");
		for (int32 Number = 1; Area.Name.IsEmpty(); ++Number) {
			const FString Candidate = FString::Printf(TEXT("%s %d"), Word, Number);
			if (!GetAreas().ContainsByPredicate([&Candidate](const FImportArea& Other) { return Other.Name.Equals(Candidate, ESearchCase::IgnoreCase); })) {
				Area.Name = Candidate;
			}
		}
	}
	auto Add = [&Area](TArray<FImportArea>& Areas, int32& ImportArea) {
		const int32 Index = Areas.Add(Area);
		if (!Areas.IsValidIndex(ImportArea) && Area.Kind == EImportAreaKind::Top) {
			ImportArea = Index;
		}
	};
	// Sanitising would drop a box that isn't an area (or is wholly off a picture): then nothing is added
	if (!KeepsEveryArea(Add)) {
		return INDEX_NONE;
	}
	EditAreas(Add);
	return Before;
}

bool USiteImportSubsystem::SetArea(int32 Index, const FImportArea& Area) {
	if (!GetAreas().IsValidIndex(Index) || !SiteImport::IsUsableArea(Area.Box)) {
		return false;
	}
	auto Replace = [Index, &Area](TArray<FImportArea>& Areas, int32&) { Areas[Index] = Area; };
	// Checked on a copy: a box wholly off a picture would be dropped
	if (!KeepsEveryArea(Replace)) {
		return false;
	}
	EditAreas(Replace);
	return true;
}

void USiteImportSubsystem::RemoveArea(int32 Index) {
	if (!GetAreas().IsValidIndex(Index)) {
		return;
	}
	EditAreas([Index](TArray<FImportArea>& Areas, int32& ImportArea) {
		Areas.RemoveAt(Index);
		ImportArea = ImportArea == Index ? INDEX_NONE : (ImportArea > Index ? ImportArea - 1 : ImportArea);
	});
}

void USiteImportSubsystem::SetImportArea(int32 Index) {
	if (GetAreas().IsValidIndex(Index) && GetAreas()[Index].Kind == EImportAreaKind::Top) {
		EditAreas([Index](TArray<FImportArea>&, int32& ImportArea) { ImportArea = Index; });
	}
}

void USiteImportSubsystem::ClearAreas() {
	EditAreas([](TArray<FImportArea>& Areas, int32& ImportArea) {
		Areas.Reset();
		ImportArea = INDEX_NONE;
	});
}

TArray<FDxfViewGuess> USiteImportSubsystem::SuggestAreas() const {
	if (!bIsDrawing || Drawing.IsEmpty()) {
		return TArray<FDxfViewGuess>();
	}
	// A drawing in metres read as mm would make the 3 m gap between views 3 km, and every line one view
	const int32 Units = ShouldSuggestMetres() ? SiteImport::DxfUnitsMetres : SiteImport::GetEffectiveUnits(Drawing, DrawingSettings);
	return SiteImport::FindDxfViews(Drawing, SiteImport::GetMetresPerUnit(Units));
}

bool USiteImportSubsystem::ShouldSuggestMetres() const {
	return bIsDrawing && !Drawing.IsEmpty() && SiteImport::ShouldReadAsMetres(DrawingPlanSize, SiteImport::GetEffectiveUnits(Drawing, DrawingSettings),
		MinDrawingSizeMetres, MaxPlanSizeMetres);
}

void USiteImportSubsystem::RebuildOverview() {
	OverviewTexture = nullptr;
	OverviewBox = FBox2D(ForceInit);
	if (bIsDrawing) {
		const FGrayImage Image = SiteImport::RasterizeDxfOverview(Drawing, OverviewSize, OverviewBox);
		OverviewTexture = AFloorplanUnderlay::CreatePictureTexture(Image, OverviewSize);
	} else if (!Floorplan.IsEmpty()) {
		OverviewBox = FBox2D(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0));
		OverviewTexture = AFloorplanUnderlay::CreatePictureTexture(Floorplan, OverviewSize);
	}
	if (!OverviewTexture) {
		OverviewBox = FBox2D(ForceInit);
	}
}

FVector2D USiteImportSubsystem::SourceToOverview(const FVector2D& Source) const {
	if (!OverviewBox.bIsValid) {
		return FVector2D::ZeroVector;
	}
	if (!bIsDrawing) {
		return Source;	// a picture's fractions already
	}
	// The picture's top is the drawing's +Y
	const FVector2D Size = OverviewBox.GetSize();
	return FVector2D((Source.X - OverviewBox.Min.X) / Size.X, (OverviewBox.Max.Y - Source.Y) / Size.Y);
}

FVector2D USiteImportSubsystem::OverviewToSource(const FVector2D& Fraction) const {
	if (!OverviewBox.bIsValid) {
		return FVector2D::ZeroVector;
	}
	if (!bIsDrawing) {
		return Fraction;
	}
	const FVector2D Size = OverviewBox.GetSize();
	return FVector2D(OverviewBox.Min.X + Fraction.X * Size.X, OverviewBox.Max.Y - Fraction.Y * Size.Y);
}

void USiteImportSubsystem::MarkPreviewDirty() {
	bPreviewDirty = true;
	LastChangeSeconds = FPlatformTime::Seconds();
}

void USiteImportSubsystem::UpdatePreview(bool bNow) {
	if (!bPreviewDirty || (!bNow && FPlatformTime::Seconds() - LastChangeSeconds < PreviewDelaySeconds)) {
		return;
	}
	bPreviewDirty = false;
	Preview = FSiteImportWalls();
	PreviewCorners.Reset();
	PreviewOverviewCorners.Reset();
	PreviewMessage.Reset();
	bPreviewOk = false;
	if (!HasFloorplan()) {
		return;
	}
	const double StartTime = FPlatformTime::Seconds();
	bPreviewOk = BuildWalls(PreviewMessage, Preview);
	if (!bPreviewOk) {
		Preview = FSiteImportWalls();
		return;
	}
	PreviewMessage = FString::Printf(TEXT("%d walls %s"), Preview.Walls.Num(), *Preview.Summary);
	PreviewCorners.Reserve(Preview.Walls.Num() * 4);
	for (const FWallBox& Wall : Preview.Walls) {
		// The box's footprint, turned by its yaw about its centre, in cm
		const FVector Centre(Wall.BottomCentre.X * 100.0, Wall.BottomCentre.Y * 100.0, AFloorplanUnderlay::HeightAboveGround);
		const FVector Along = FRotator(0.0, Wall.Yaw, 0.0).RotateVector(FVector(Wall.Size.X * 50.0, 0.0, 0.0));
		const FVector Across = FRotator(0.0, Wall.Yaw, 0.0).RotateVector(FVector(0.0, Wall.Size.Y * 50.0, 0.0));
		PreviewCorners.Add(Centre - Along - Across);
		PreviewCorners.Add(Centre + Along - Across);
		PreviewCorners.Add(Centre + Along + Across);
		PreviewCorners.Add(Centre - Along + Across);
	}
	PreviewOverviewCorners.Reserve(PreviewCorners.Num());
	for (const FVector& Corner : PreviewCorners) {
		PreviewOverviewCorners.Add(SourceToOverview(WorldToSource(Corner)));
	}
	UE_LOG(LogSiteImport, Verbose, TEXT("Preview: %s (%.0f ms)"), *PreviewMessage, (FPlatformTime::Seconds() - StartTime) * 1000.0);
}

bool USiteImportSubsystem::BuildWalls(FString& OutMessage, FSiteImportWalls& Out) const {
	return bIsDrawing ? BuildDrawingWalls(Drawing, DrawingSettings, OutMessage, Out)
		: BuildPictureWalls(Floorplan, Settings, GetPlanSizeMetres(), OutMessage, Out);
}

bool USiteImportSubsystem::GetKeepAreaWorldCorners(TArray<FVector>& OutCorners) const {
	OutCorners.Reset();
	if (!HasKeepArea()) {
		return false;
	}
	const FBox2D& Area = GetKeepArea();
	for (const FVector2D& Corner : { Area.Min, FVector2D(Area.Max.X, Area.Min.Y), Area.Max, FVector2D(Area.Min.X, Area.Max.Y) }) {
		OutCorners.Add(SourceToWorld(Corner));
	}
	return true;
}

FVector2D USiteImportSubsystem::WorldToSource(const FVector& World) const {
	// Metres on world axes, then the source's own: a picture's fractions (X right, Y down, centred on the origin, its top
	// towards +X), a drawing's units (its right +Y, its up +X, about its origin)
	const FVector2D Metres(World.X / 100.0, World.Y / 100.0);
	if (bIsDrawing) {
		const double MetresPerUnit = SiteImport::GetMetresPerUnit(SiteImport::GetEffectiveUnits(Drawing, DrawingSettings));
		return SiteImport::GetDxfOrigin(Drawing, DrawingSettings) + FVector2D(Metres.Y, Metres.X) / MetresPerUnit;
	}
	const FVector2D PlanSize = SiteImport::GetPlanSizeMetres(Floorplan, Settings.MetresPerPixel);
	return FVector2D(0.5 + Metres.Y / PlanSize.Y, 0.5 - Metres.X / PlanSize.X);
}

FVector USiteImportSubsystem::SourceToWorld(const FVector2D& Source) const {
	FVector2D Metres;
	if (bIsDrawing) {
		const double MetresPerUnit = SiteImport::GetMetresPerUnit(SiteImport::GetEffectiveUnits(Drawing, DrawingSettings));
		const FVector2D Offset = (Source - SiteImport::GetDxfOrigin(Drawing, DrawingSettings)) * MetresPerUnit;
		Metres = FVector2D(Offset.Y, Offset.X);
	} else {
		const FVector2D PlanSize = SiteImport::GetPlanSizeMetres(Floorplan, Settings.MetresPerPixel);
		Metres = FVector2D((0.5 - Source.Y) * PlanSize.X, (Source.X - 0.5) * PlanSize.Y);
	}
	return FVector(Metres.X * 100.0, Metres.Y * 100.0, AFloorplanUnderlay::HeightAboveGround);
}

void USiteImportSubsystem::RasterizeDrawing() {
	Floorplan = SiteImport::RasterizeDxf(Drawing, DrawingSettings, AFloorplanUnderlay::MaxTextureSize, DrawingMetresPerPixel);
	DrawingPlanSize = SiteImport::GetDxfPlanSizeMetres(Drawing, DrawingSettings);
	DrawingReach = SiteImport::GetDxfReachMetres(Drawing, DrawingSettings);
	bDrawingOriginInsideWallLayers = SiteImport::IsDrawingOriginInsideWallLayers(Drawing, DrawingSettings);
	RebuildUnderlay();
}

void USiteImportSubsystem::ClearFloorplan() {
	bIsDrawing = false;
	Drawing = FDxfDrawing();
	DrawingMetresPerPixel = 0.0;
	DrawingPlanSize = FVector2D::ZeroVector;
	Floorplan = FGrayImage();
	FloorplanName.Reset();
	SourceFile.Reset();
	AutomaticThreshold = 0;
	RebuildUnderlay();
	RebuildOverview();
	MarkPreviewDirty();
	++FloorplanRevision;
}

void USiteImportSubsystem::KeepUnreadableFloorplan(const FString& Path) {
	ClearFloorplan();
	FloorplanName = FPaths::GetCleanFilename(Path);
	SourceFile = Path;
	// The panel then shows the drawing settings (saved with it) for a drawing, not a picture's scale and threshold
	bIsDrawing = SiteImport::IsDxfFile(Path);
}

void USiteImportSubsystem::SetSettings(const FFloorplanSettings& NewSettings) {
	FFloorplanSettings Sanitized = NewSettings;
	Sanitized.Sanitize();
	const bool bChanged = !(GetBuildKey(Sanitized) == GetBuildKey(Settings));
	Settings = MoveTemp(Sanitized);
	UpdateUnderlay();
	if (bChanged) {
		MarkPreviewDirty();
	}
}

double USiteImportSubsystem::DetectWallAngle() const {
	if (bIsDrawing) {
		return 0.0;	// a drawing's walls keep their own angles
	}
	const uint8 Threshold = Settings.Threshold < 0 ? AutomaticThreshold : uint8(FMath::Clamp(Settings.Threshold, 0, 255));
	return SiteImport::FindWallAngle(Floorplan, Threshold, Settings.bInvert, Settings.KeepArea);
}

void USiteImportSubsystem::SetShowPicture(bool bShow) {
	bShowPicture = bShow;
	UpdateUnderlay();
}

void USiteImportSubsystem::SetPictureOpacity(float Opacity) {
	PictureOpacity = FMath::Clamp(Opacity, 0.f, 1.f);
	UpdateUnderlay();
}

void USiteImportSubsystem::RebuildUnderlay() {
	UWorld* World = GetWorld();
	if (!HasFloorplan() || !World) {
		if (IsValid(Underlay)) {
			Underlay->Destroy();
		}
		Underlay = nullptr;
		return;
	}
	if (!IsValid(Underlay)) {
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Underlay = World->SpawnActor<AFloorplanUnderlay>(SpawnParams);
		if (!Underlay) {
			return;
		}
	}
	Underlay->SetPicture(Floorplan);
	UpdateUnderlay();
}

void USiteImportSubsystem::UpdateUnderlay() {
	if (!IsValid(Underlay)) {
		return;
	}
	Underlay->SetPlanSize(GetPlanSizeMetres());
	if (Underlay->GetOpacity() != PictureOpacity) {
		Underlay->SetOpacity(PictureOpacity);
	}
	if (Underlay->IsHidden() == bShowPicture) {
		Underlay->SetActorHiddenInGame(!bShowPicture);
	}
}

double USiteImportSubsystem::GetPixelsBetween(const FVector& From, const FVector& To) const {
	return FVector::Dist2D(From, To) / 100.0 / SiteImport::ClampMetresPerPixel(Settings.MetresPerPixel);
}

bool USiteImportSubsystem::SetScaleFromMeasurement(double Pixels, double Metres) {
	if (Pixels <= 0.0 || Metres <= 0.0 || bIsDrawing) {
		return false;	// a drawing's scale comes from its units
	}
	const double MetresPerPixel = Metres / Pixels;
	if (MetresPerPixel < MinMetresPerPixel || MetresPerPixel > MaxMetresPerPixel) {
		return false;
	}
	FFloorplanSettings Measured = Settings;
	Measured.MetresPerPixel = MetresPerPixel;
	SetSettings(Measured);
	return true;
}

void USiteImportSubsystem::MarkGenerated(TConstArrayView<AActor*> Walls) {
	if (ULayoutUndoRedoSystem* UndoRedo = GetUndoRedo()) {
		for (AActor* Wall : Walls) {
			if (Wall) {
				GeneratedIds.Add(UndoRedo->GetObjectId(*Wall));
			}
		}
	}
}

bool USiteImportSubsystem::Generate(FString& OutMessage) {
	ULayoutEditorSystem* Layout = GetLayout();
	ULayoutUndoRedoSystem* UndoRedo = GetUndoRedo();
	if (!Layout || !UndoRedo) {
		OutMessage = TEXT("No layout to place walls in");
		return false;
	}
	if (!HasFloorplan()) {
		OutMessage = TEXT("Open a floorplan picture or drawing first");
		return false;
	}
	const int32 WallType = Layout->GetWallType();
	const FVector DefaultSize = Layout->GetDefaultSize(WallType);
	if (DefaultSize.GetMin() <= 0.0) {
		OutMessage = TEXT("The layout has no Wall type to place");
		return false;
	}

	// Checked before anything is built or removed: a wrong scale or wrong units shouldn't cost the walls already there.
	// The preview is the same build: placed as it is when it's up to date
	const double StartTime = FPlatformTime::Seconds();
	FSiteImportWalls Built;
	if (!bPreviewDirty && bPreviewOk) {
		Built = Preview;
	} else if (!BuildWalls(OutMessage, Built)) {
		return false;
	}

	int32 Removed = 0;
	const int32 Placed = PlaceWalls(Built.Walls, WallType, DefaultSize, Removed);
	OutMessage = FString::Printf(TEXT("Placed %d walls %s"), Placed, *Built.Summary);
	AppendPlacementNotes(OutMessage, Built, Placed, Removed);
	UE_LOG(LogSiteImport, Log, TEXT("%s (%.0f ms)"), *OutMessage, (FPlatformTime::Seconds() - StartTime) * 1000.0);
	return Placed > 0;
}

int32 USiteImportSubsystem::PlaceWalls(const TArray<FWallBox>& Walls, int32 WallType, const FVector& DefaultSize, int32& OutRemoved) {
	ULayoutEditorSystem* Layout = GetLayout();
	ULayoutUndoRedoSystem* UndoRedo = GetUndoRedo();
	check(Layout && UndoRedo);

	// Removing the old walls and placing the new ones is one Ctrl+Z
	UndoRedo->BeginStepGroup();
	OutRemoved = ClearGenerated();
	TArray<AActor*> Placed;
	Placed.Reserve(Walls.Num());
	for (const FWallBox& Wall : Walls) {
		if (AActor* Actor = Layout->SpawnObject(WallType, Wall.BottomCentre * 100.0, float(Wall.Yaw), Wall.Size / DefaultSize)) {
			Placed.Add(Actor);
		}
	}
	UndoRedo->RecordPlaced(Placed);
	UndoRedo->EndStepGroup();
	for (AActor* Actor : Placed) {
		GeneratedIds.Add(UndoRedo->GetObjectId(*Actor));
	}
	return Placed.Num();
}

int32 USiteImportSubsystem::ClearGenerated() {
	const TArray<AActor*> Actors = GetGeneratedActors();
	ULayoutEditorSystem* Layout = GetLayout();
	if (Actors.IsEmpty() || !Layout) {
		return 0;
	}
	if (ULayoutUndoRedoSystem* UndoRedo = GetUndoRedo()) {
		UndoRedo->RecordDeleting(Actors);
	}
	for (AActor* Actor : Actors) {
		Layout->DeleteObject(Actor);
	}
	return Actors.Num();
}

TArray<AActor*> USiteImportSubsystem::GetGeneratedActors() const {
	TArray<AActor*> Actors;
	if (const ULayoutUndoRedoSystem* UndoRedo = GetUndoRedo()) {
		// Every way a layout object goes (delete, undo, loading a layout, removing its type) destroys the actor, so a
		// living actor is still in the layout
		for (const int32 Id : GeneratedIds) {
			if (AActor* Actor = UndoRedo->FindObjectById(Id)) {
				Actors.Add(Actor);
			}
		}
	}
	return Actors;
}

int32 USiteImportSubsystem::GetGeneratedCount() const {
	int32 Count = 0;
	if (const ULayoutUndoRedoSystem* UndoRedo = GetUndoRedo()) {
		for (const int32 Id : GeneratedIds) {
			Count += UndoRedo->FindObjectById(Id) != nullptr ? 1 : 0;
		}
	}
	return Count;
}
