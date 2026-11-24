#include "SiteImportSubsystem.h"

#include "Engine/World.h"
#include "FileDialogs.h"
#include "FloorplanUnderlay.h"
#include "LayoutEditorSystem.h"
#include "LayoutUndoRedoSystem.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogSiteImport, Log, All);

namespace {
	/** Walls built from a floorplan, ready to place, and what Generate's message says about them */
	struct FBuiltWalls {
		TArray<FWallBox> Walls;
		FVector2D PlanSize = FVector2D::ZeroVector;
		FString Summary;

		/** What to change for fewer walls, and what to check when the plan is too large: the source's own settings */
		const TCHAR* FewerWallsHint = TEXT("");
		const TCHAR* ScaleSetting = TEXT("");
	};

	/** Walls from a picture (SiteImport::BuildWallsFromImage). False, with OutMessage, if they can't or shouldn't be placed */
	bool BuildPictureWalls(const FGrayImage& Picture, const FFloorplanSettings& Settings, const FVector2D& PlanSize, FString& OutMessage, FBuiltWalls& Out) {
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
			OutMessage = Settings.KeepArea.bIsValid ? TEXT("No walls inside the keep area: draw it again, or use Whole plan")
				: TEXT("No walls found: try another threshold, or Light walls on dark");
			return false;
		}
		Out.Walls = MoveTemp(Result.Walls);
		Out.PlanSize = Result.PlanSizeMetres;
		Out.Summary = FString::Printf(TEXT("on a %.0f x %.0f m plan (threshold %d, %d marks ignored, gaps up to %.2f m filled%s%s)"),
			Out.PlanSize.Y, Out.PlanSize.X, Result.Threshold, Result.MarksRemoved, Result.GapWidthFilled,
			Result.ThinLineWidth > 0.0 ? *FString::Printf(TEXT(", lines under %.2f m ignored"), Result.ThinLineWidth)
				: (Settings.MinLineThickness > 0.0 ? TEXT(", Ignore lines thinner than is too fine for this picture's pixels: no lines ignored") : TEXT("")),
			Settings.KeepArea.bIsValid ? TEXT(", inside the keep area") : TEXT(""));
		Out.FewerWallsHint = TEXT("a coarser grid cell or larger Ignore marks gives fewer");
		Out.ScaleSetting = TEXT("scale");
		return true;
	}

	/** Walls from a DXF drawing (SiteImport::BuildWallsFromDxf). False, with OutMessage, if they can't or shouldn't be placed */
	bool BuildDrawingWalls(const FDxfDrawing& Drawing, const FDxfSettings& Settings, FString& OutMessage, FBuiltWalls& Out) {
		// Before the size checks: no wall line in the keep area has no size, and isn't a units problem
		if (Settings.KeepArea.bIsValid && !SiteImport::GetDxfPlanBounds(Drawing, Settings).bIsValid) {
			OutMessage = TEXT("No wall lines inside the keep area: draw it again, or use Whole plan");
			return false;
		}
		const FVector2D PlanSize = SiteImport::GetDxfPlanSizeMetres(Drawing, Settings);
		const FString Units = SiteImport::GetUnitsName(SiteImport::GetEffectiveUnits(Drawing, Settings));
		if (PlanSize.GetMax() > USiteImportSubsystem::MaxPlanSizeMetres) {
			OutMessage = FString::Printf(TEXT("The wall layers cover %.0f x %.0f m (units: %s; at most %.0f m): check the units, or a stray line far away on those layers"),
				PlanSize.Y, PlanSize.X, *Units, USiteImportSubsystem::MaxPlanSizeMetres);
			return false;
		}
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
			OutMessage = Settings.KeepArea.bIsValid ? TEXT("No walls inside the keep area: draw it again, or use Whole plan")
				: TEXT("No walls found: tick the layers the walls are drawn on");
			return false;
		}
		Out.Walls = MoveTemp(Result.Walls);
		Out.PlanSize = PlanSize;
		Out.Summary = FString::Printf(TEXT("on a %.0f x %.0f m plan (%d from pairs of lines, %d from single lines%s%s)"),
			PlanSize.Y, PlanSize.X, Result.PairedWalls, Result.SingleLineWalls,
			Settings.ExcludedBlocks.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", %d blocks left out"), Settings.ExcludedBlocks.Num()),
			Settings.KeepArea.bIsValid ? TEXT(", inside the keep area") : TEXT(""));
		Out.FewerWallsHint = TEXT("untick layers that aren't walls");
		Out.ScaleSetting = TEXT("units");
		return true;
	}

	/** The end of Generate's message: what was replaced, and warnings */
	void AppendPlacementNotes(FString& Message, const FBuiltWalls& Built, int32 Placed, int32 Removed) {
		if (Removed > 0) {
			Message += FString::Printf(TEXT(", replacing %d"), Removed);
		}
		if (Placed > USiteImportSubsystem::WarnWalls) {
			Message += FString::Printf(TEXT(". That's a lot of walls: %s"), Built.FewerWallsHint);
		}
		if (Built.PlanSize.GetMax() > USiteImportSubsystem::FloorSizeMetres) {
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

void USiteImportSubsystem::MarkLayoutChanged() const {
	// The floorplan is saved with the layout but isn't undoable: changing it still needs saving (loading marks it saved after)
	if (ULayoutUndoRedoSystem* Undo = GetUndoRedo()) {
		Undo->MarkChanged();
	}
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
	// The keep area was in the last picture's fractions: a new picture is all kept. (Not in SetFloorplan, which loading a
	// layout calls after applying its saved settings.) The other settings carry over, like the scale
	FFloorplanSettings Kept = Settings;
	Kept.KeepArea = FBox2D(ForceInit);
	SetSettings(Kept);
	UE_LOG(LogSiteImport, Log, TEXT("Floorplan %s: %d x %d px, automatic threshold %d"), *Path, Floorplan.Width, Floorplan.Height, AutomaticThreshold);
	return true;
}

void USiteImportSubsystem::SetFloorplan(FGrayImage&& Image, const FString& DisplayName, const FString& InSourceFile) {
	MarkLayoutChanged();
	bIsDrawing = false;
	Drawing = FDxfDrawing();
	Floorplan = MoveTemp(Image);
	FloorplanName = DisplayName;
	SourceFile = InSourceFile;
	AutomaticThreshold = SiteImport::FindThreshold(Floorplan);
	RebuildUnderlay();
}

void USiteImportSubsystem::SetDrawing(FDxfDrawing&& InDrawing, const FString& DisplayName, const FString& InSourceFile, const FDxfSettings* InSettings) {
	MarkLayoutChanged();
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
		DrawingSettings.KeepArea = FBox2D(ForceInit);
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
		DrawingSettings.Origin = SiteImport::GetDxfOrigin(Drawing, DrawingSettings);
		DrawingSettings.bHasOrigin = true;
	}
	DrawingSettings.Sanitize();
	RasterizeDrawing();
}

void USiteImportSubsystem::SetDrawingSettings(const FDxfSettings& NewSettings) {
	MarkLayoutChanged();
	FDxfSettings Sanitized = NewSettings;
	Sanitized.Sanitize();
	const bool bRedraw = SiteImport::ChangesDrawingPicture(DrawingSettings, Sanitized);
	DrawingSettings = MoveTemp(Sanitized);
	if (bIsDrawing && bRedraw) {
		RasterizeDrawing();
	}
}

void USiteImportSubsystem::CentreDrawingOnWallLayers() {
	MarkLayoutChanged();
	FDxfSettings Centred = DrawingSettings;
	Centred.bHasOrigin = false;
	Centred.Origin = SiteImport::GetDxfOrigin(Drawing, Centred);
	Centred.bHasOrigin = true;
	SetDrawingSettings(Centred);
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
	// Marked changed by SetDrawingSettings / SetSettings, only once the area is accepted
	// Checked on a copy, so an area that isn't one (a line, wholly off the floorplan) leaves the one there was
	if (bIsDrawing) {
		FDxfSettings NewSettings = DrawingSettings;
		NewSettings.KeepArea = Area;
		NewSettings.Sanitize();
		const bool bOnDrawing = NewSettings.KeepArea.bIsValid && NewSettings.KeepArea.Intersect(SiteImport::GetDxfPlanBounds(Drawing, DrawingSettings, false));
		if (Area.bIsValid && !bOnDrawing) {
			return false;
		}
		SetDrawingSettings(NewSettings);
	} else {
		FFloorplanSettings NewSettings = Settings;
		NewSettings.KeepArea = Area;
		NewSettings.Sanitize();
		if (Area.bIsValid && !NewSettings.KeepArea.bIsValid) {
			return false;
		}
		SetSettings(NewSettings);
	}
	return true;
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
	RebuildUnderlay();
}

void USiteImportSubsystem::ClearFloorplan() {
	MarkLayoutChanged();
	bIsDrawing = false;
	Drawing = FDxfDrawing();
	DrawingMetresPerPixel = 0.0;
	DrawingPlanSize = FVector2D::ZeroVector;
	Floorplan = FGrayImage();
	FloorplanName.Reset();
	SourceFile.Reset();
	AutomaticThreshold = 0;
	RebuildUnderlay();
}

void USiteImportSubsystem::KeepUnreadableFloorplan(const FString& Path) {
	ClearFloorplan();
	FloorplanName = FPaths::GetCleanFilename(Path);
	SourceFile = Path;
	// The panel then shows the drawing settings (saved with it) for a drawing, not a picture's scale and threshold
	bIsDrawing = SiteImport::IsDxfFile(Path);
}

void USiteImportSubsystem::SetSettings(const FFloorplanSettings& NewSettings) {
	MarkLayoutChanged();
	Settings = NewSettings;
	Settings.Sanitize();
	UpdateUnderlay();
}

double USiteImportSubsystem::DetectWallAngle() const {
	if (bIsDrawing) {
		return 0.0;	// a drawing's walls keep their own angles
	}
	const uint8 Threshold = Settings.Threshold < 0 ? AutomaticThreshold : uint8(FMath::Clamp(Settings.Threshold, 0, 255));
	return SiteImport::FindWallAngle(Floorplan, Threshold, Settings.bInvert, Settings.KeepArea);
}

void USiteImportSubsystem::SetShowPicture(bool bShow) {
	MarkLayoutChanged();
	bShowPicture = bShow;
	UpdateUnderlay();
}

void USiteImportSubsystem::SetPictureOpacity(float Opacity) {
	MarkLayoutChanged();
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
	// Marked changed by SetSettings, only once the measurement is accepted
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

	// Checked before anything is built or removed: a wrong scale or wrong units shouldn't cost the walls already there
	const double StartTime = FPlatformTime::Seconds();
	FBuiltWalls Built;
	const bool bBuilt = bIsDrawing ? BuildDrawingWalls(Drawing, DrawingSettings, OutMessage, Built)
		: BuildPictureWalls(Floorplan, Settings, GetPlanSizeMetres(), OutMessage, Built);
	if (!bBuilt) {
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
