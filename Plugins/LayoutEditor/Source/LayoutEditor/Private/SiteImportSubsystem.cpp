#include "SiteImportSubsystem.h"

#include "Engine/World.h"
#include "FileDialogs.h"
#include "FloorplanUnderlay.h"
#include "LayoutEditorSystem.h"
#include "LayoutUndoRedoSystem.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogSiteImport, Log, All);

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
	// The image extensions SiteImport::IsFloorplanImageFile reads; "All files" lets a PDF or DWG through, so
	// LoadFloorplan can say what to do with it
	return FileDialogs::OpenFile(GetWorld(), TEXT("Open floorplan"),
		TEXT("Floorplan images (*.png, *.jpg, *.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All files (*.*)\0*.*\0"), FString(), OutPath, OutError);
}

bool USiteImportSubsystem::LoadFloorplan(const FString& Path, FString& OutError) {
	FGrayImage Image;
	if (!SiteImport::LoadGrayImage(Path, Image, OutError)) {
		return false;
	}
	SetFloorplan(MoveTemp(Image), FPaths::GetCleanFilename(Path), FPaths::ConvertRelativePathToFull(Path));
	UE_LOG(LogSiteImport, Log, TEXT("Floorplan %s: %d x %d px, automatic threshold %d"), *Path, Floorplan.Width, Floorplan.Height, AutomaticThreshold);
	return true;
}

void USiteImportSubsystem::SetFloorplan(FGrayImage&& Image, const FString& DisplayName, const FString& InSourceFile) {
	Floorplan = MoveTemp(Image);
	FloorplanName = DisplayName;
	SourceFile = InSourceFile;
	AutomaticThreshold = SiteImport::FindThreshold(Floorplan);
	RebuildUnderlay();
}

void USiteImportSubsystem::ClearFloorplan() {
	Floorplan = FGrayImage();
	FloorplanName.Reset();
	SourceFile.Reset();
	AutomaticThreshold = 0;
	RebuildUnderlay();
}

void USiteImportSubsystem::KeepUnreadablePicture(const FString& Path) {
	ClearFloorplan();
	FloorplanName = FPaths::GetCleanFilename(Path);
	SourceFile = Path;
}

void USiteImportSubsystem::SetSettings(const FFloorplanSettings& NewSettings) {
	Settings = NewSettings;
	Settings.Sanitize();
	UpdateUnderlay();
}

double USiteImportSubsystem::DetectWallAngle() const {
	const uint8 Threshold = Settings.Threshold < 0 ? AutomaticThreshold : uint8(FMath::Clamp(Settings.Threshold, 0, 255));
	return SiteImport::FindWallAngle(Floorplan, Threshold, Settings.bInvert);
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
	if (Pixels <= 0.0 || Metres <= 0.0) {
		return false;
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
		OutMessage = TEXT("Open a floorplan image first");
		return false;
	}
	const int32 WallType = Layout->GetWallType();
	const FVector DefaultSize = Layout->GetDefaultSize(WallType);
	if (DefaultSize.GetMin() <= 0.0) {
		OutMessage = TEXT("The layout has no Wall type to place");
		return false;
	}

	// Checked before anything is built or removed: a wrong scale shouldn't cost the walls already there
	const FVector2D PlanSize = GetPlanSizeMetres();
	if (PlanSize.GetMax() > MaxPlanSizeMetres) {
		OutMessage = FString::Printf(TEXT("At %.4f m per pixel the plan is %.0f x %.0f m (at most %.0f m): check the scale"),
			Settings.MetresPerPixel, PlanSize.Y, PlanSize.X, MaxPlanSizeMetres);
		return false;
	}

	// Walls thinner than a block can be are snapped to it at their first edit: don't make them
	FFloorplanSettings Used = Settings;
	Used.CellSize = FMath::Max(Used.CellSize, ULayoutEditorSystem::MinBlockSize);
	const double StartTime = FPlatformTime::Seconds();
	const FFloorplanResult Result = SiteImport::BuildWallsFromImage(Floorplan, Used, MaxWalls);
	if (Result.bTooManyWalls) {
		OutMessage = FString::Printf(TEXT("That would make more than %d walls: check the scale and threshold, or raise Ignore marks or Grid cell"), MaxWalls);
		return false;
	}
	if (Result.Walls.IsEmpty()) {
		OutMessage = TEXT("No walls found: try another threshold, or Light walls on dark");
		return false;
	}

	// Removing the old walls and placing the new ones is one Ctrl+Z
	UndoRedo->BeginStepGroup();
	const int32 Removed = ClearGenerated();
	TArray<AActor*> Placed;
	Placed.Reserve(Result.Walls.Num());
	for (const FWallBox& Wall : Result.Walls) {
		if (AActor* Actor = Layout->SpawnObject(WallType, Wall.BottomCentre * 100.0, float(Wall.Yaw), Wall.Size / DefaultSize)) {
			Placed.Add(Actor);
		}
	}
	UndoRedo->RecordPlaced(Placed);
	UndoRedo->EndStepGroup();
	for (AActor* Actor : Placed) {
		GeneratedIds.Add(UndoRedo->GetObjectId(*Actor));
	}

	OutMessage = FString::Printf(TEXT("Placed %d walls on a %.0f x %.0f m plan (threshold %d, %d marks ignored, gaps up to %.2f m filled)"),
		Placed.Num(), Result.PlanSizeMetres.Y, Result.PlanSizeMetres.X, Result.Threshold, Result.MarksRemoved, Result.GapWidthFilled);
	if (Removed > 0) {
		OutMessage += FString::Printf(TEXT(", replacing %d"), Removed);
	}
	if (Placed.Num() > WarnWalls) {
		OutMessage += TEXT(". That's a lot of walls: a coarser grid cell or larger Ignore marks gives fewer");
	}
	if (Result.PlanSizeMetres.GetMax() > FloorSizeMetres) {
		OutMessage += FString::Printf(TEXT(". The plan is larger than the %.0f m floor: check the scale"), FloorSizeMetres);
	}
	if (Placed.Num() < Result.Walls.Num()) {
		OutMessage += FString::Printf(TEXT(". %d couldn't be placed"), Result.Walls.Num() - Placed.Num());
	}
	UE_LOG(LogSiteImport, Log, TEXT("%s (%.0f ms)"), *OutMessage, (FPlatformTime::Seconds() - StartTime) * 1000.0);
	return !Placed.IsEmpty();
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
