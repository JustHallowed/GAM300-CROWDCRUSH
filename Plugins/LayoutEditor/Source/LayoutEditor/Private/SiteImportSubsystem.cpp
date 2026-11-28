#include "SiteImportSubsystem.h"

#include "Algo/Count.h"
#include "ControllerFloorFragment.h"
#include "CrowdEscalator.h"
#include "CrowdZoneSubsystem.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FileDialogs.h"
#include "FloorplanUnderlay.h"
#include "HAL/FileManager.h"
#include "LayoutEditorSystem.h"
#include "LayoutObjectState.h"
#include "LayoutUndoRedoSystem.h"
#include "Misc/Paths.h"
#include "SpawnerWaypoint.h"

DEFINE_LOG_CATEGORY_STATIC(LogSiteImport, Log, All);

namespace {
	/** Whether a build depends on the areas' names: a drawing's Labels layers leave out views' titles by them */
	bool DependsOnAreaNames(const FFloorplanSettings&) {
		return false;
	}

	bool DependsOnAreaNames(const FDxfSettings& Settings) {
		return Settings.LayerRoles.ContainsByPredicate([](const FDxfLayerRole& Role) { return Role.Role == EDxfLayerRole::Labels; });
	}

	/**
	 * What a settings struct's walls depend on, for telling a change that the preview must follow from one it needn't (an
	 * area renamed, a side view without levels added or moved): the settings with the areas reduced to the floors (top
	 * areas: box, height, shift and area index; their names too when the build depends on them, DependsOnAreaNames), the
	 * side views with section levels (box, levels, datum, direction: their fits give the Floors shapes' heights), which is
	 * the main one, and whether there are areas without a top view (Generate refuses then). The index because the
	 * preview's floors are shown by it (FSiteImportFloor::AreaIndex): removing an area before a floor rebuilds it
	 */
	template <typename SettingsType>
	SettingsType GetBuildKey(const SettingsType& Settings) {
		constexpr int32 AreasButNoTop = INDEX_NONE - 1;
		SettingsType Key = Settings;
		Key.Areas.Reset();
		Key.ImportArea = Settings.Areas.IsEmpty() ? INDEX_NONE : AreasButNoTop;
		for (int32 Index = 0; Index < Settings.Areas.Num(); ++Index) {
			const FImportArea& Area = Settings.Areas[Index];
			if (Area.Kind == EImportAreaKind::Side && !Area.SectionLevels.IsEmpty()) {
				FImportArea Side;
				Side.Name = DependsOnAreaNames(Settings) ? FString::Printf(TEXT("%d %s"), Index, *Area.Name) : FString::FromInt(Index);
				Side.Kind = EImportAreaKind::Side;
				Side.Box = Area.Box;
				Side.SectionLevels = Area.SectionLevels;
				Side.DatumLevelIndex = Area.DatumLevelIndex;
				Side.DatumHeight = Area.DatumHeight;
				Side.SectionDirection = Area.SectionDirection;
				Key.Areas.Add(Side);
				continue;
			}
			if (Area.Kind != EImportAreaKind::Top) {
				continue;
			}
			FImportArea Floor;
			Floor.Name = DependsOnAreaNames(Settings) ? FString::Printf(TEXT("%d %s"), Index, *Area.Name) : FString::FromInt(Index);
			Floor.Box = Area.Box;
			Floor.FloorHeight = Area.FloorHeight;
			Floor.Shift = Area.Shift;
			if (Index == Settings.ImportArea) {
				Key.ImportArea = Key.Areas.Num();
			}
			Key.Areas.Add(Floor);
		}
		return Key;
	}

	/**
	 * What a drawing's side areas' fits (SiteImport::FitSectionDirection) read, for keeping them while nothing else changes:
	 * the settings without the floors' heights and links, the datum, the names, and the wall and placing settings (dragging
	 * a height or the datum doesn't fit every side view again every frame)
	 */
	FDxfSettings GetSectionFitKey(const FDxfSettings& Settings) {
		FDxfSettings Key = Settings;
		const FDxfSettings Defaults;
		Key.MaxPairGap = Defaults.MaxPairGap;
		Key.SingleLineThickness = Defaults.SingleLineThickness;
		Key.MinSegmentLength = Defaults.MinSegmentLength;
		Key.WallHeight = Defaults.WallHeight;
		Key.BarrierHeight = Defaults.BarrierHeight;
		Key.BoxHeight = Defaults.BoxHeight;
		Key.TopFloorPillarHeight = Defaults.TopFloorPillarHeight;
		Key.TopFloorEscalatorRise = Defaults.TopFloorEscalatorRise;
		Key.Origin = Defaults.Origin;
		Key.bHasOrigin = Defaults.bHasOrigin;
		Key.bUseDrawingOrigin = Defaults.bUseDrawingOrigin;
		Key.KeepArea = Defaults.KeepArea;
		Key.ImportArea = Defaults.ImportArea;
		for (FImportArea& Area : Key.Areas) {
			Area.Name.Reset();
			Area.FloorHeight = 0.0;
			Area.UnlinkFromLevel();
			Area.DatumLevelIndex = 0;
			Area.DatumHeight = 0.0;
		}
		return Key;
	}

	/** "11 m / 16 m" */
	FString JoinHeights(TConstArrayView<double> Heights) {
		TArray<FString> Texts;
		for (const double Height : Heights) {
			Texts.Add(SiteImport::FormatFloorHeight(Height));
		}
		return FString::Join(Texts, TEXT(" / "));
	}

	/** "a", "a and b", "a, b and c" */
	FString JoinWithAnd(const TArray<FString>& Parts) {
		if (Parts.Num() < 2) {
			return Parts.IsEmpty() ? FString() : Parts[0];
		}
		return FString::Printf(TEXT("%s and %s"), *FString::Join(TArrayView<const FString>(Parts.GetData(), Parts.Num() - 1), TEXT(", ")), *Parts.Last());
	}

	/** "7 barriers", "13 pillars", "11 boxes", "12 gantries", "8 escalators", "3 stairs" (kinds with none left out), in that order */
	TArray<FString> FormatObjectCounts(const FSiteImportObjectCounts& Counts) {
		TArray<FString> Parts;
		auto AddCount = [&Parts](int32 Count, const TCHAR* One, const TCHAR* Many) {
			if (Count > 0) {
				Parts.Add(USiteImportSubsystem::CountOf(Count, One, Many));
			}
		};
		AddCount(Counts.Barriers, TEXT("barrier"), TEXT("barriers"));
		AddCount(Counts.Pillars, TEXT("pillar"), TEXT("pillars"));
		AddCount(Counts.Boxes, TEXT("box"), TEXT("boxes"));
		AddCount(Counts.Gantries, TEXT("gantry"), TEXT("gantries"));
		AddCount(Counts.Escalators, TEXT("escalator"), TEXT("escalators"));
		AddCount(Counts.Stairs, TEXT("stair"), TEXT("stairs"));
		return Parts;
	}

	/** "7 spawners", "28 waypoints" (kinds with none left out) */
	TArray<FString> FormatLabelCounts(int32 Spawners, int32 Waypoints) {
		TArray<FString> Parts;
		if (Spawners > 0) {
			Parts.Add(USiteImportSubsystem::CountOf(Spawners, TEXT("spawner"), TEXT("spawners")));
		}
		if (Waypoints > 0) {
			Parts.Add(USiteImportSubsystem::CountOf(Waypoints, TEXT("waypoint"), TEXT("waypoints")));
		}
		return Parts;
	}

	/**
	 * "13 walls, 7 barriers, 13 pillars, 14 boxes, 12 gantries, 8 escalators, 7 spawners, 28 waypoints and 6 slabs": kinds
	 * with none left out, walls too unless there are objects ("0 walls" when there's nothing at all)
	 */
	FString DescribeCounts(int32 Walls, const FSiteImportObjectCounts& Objects, int32 Slabs, int32 Spawners, int32 Waypoints) {
		TArray<FString> Parts;
		if (Walls > 0 || Objects.GetTotal() + Spawners + Waypoints == 0) {
			Parts.Add(USiteImportSubsystem::CountOf(Walls, TEXT("wall"), TEXT("walls")));
		}
		Parts.Append(FormatObjectCounts(Objects));
		Parts.Append(FormatLabelCounts(Spawners, Waypoints));
		if (Slabs > 0) {
			Parts.Add(USiteImportSubsystem::CountOf(Slabs, TEXT("slab"), TEXT("slabs")));
		}
		return JoinWithAnd(Parts);
	}

	/** How many of the label points are spawners */
	int32 CountSpawners(TConstArrayView<FDxfLabelPoint> Points) {
		return int32(Algo::CountIf(Points, [](const FDxfLabelPoint& Point) { return Point.bSpawner; }));
	}

	/** DescribeCounts of what a build makes */
	FString DescribeBuildCounts(const FSiteImportBuild& Built) {
		const int32 Spawners = CountSpawners(Built.LabelPoints);
		return DescribeCounts(Built.Walls.Num(), USiteImportSubsystem::CountObjectsByKind(Built.Objects), Built.Slabs.Num(), Spawners,
			Built.LabelPoints.Num() - Spawners);
	}

	/**
	 * What the preview and Generate say about a build's label points, or empty: names shared (all but the first get
	 * another), spawn areas cut to the most, texts left out as views' titles
	 */
	FString DescribeLabelPointNotes(const FSiteImportBuild& Built) {
		TArray<FString> Notes;
		const TArray<FString>& Names = Built.DuplicateLabelNames;
		if (!Names.IsEmpty()) {
			constexpr int32 MaxNamesShown = 5;
			TArray<FString> Shown(Names.GetData(), FMath::Min(Names.Num(), MaxNamesShown));
			if (Names.Num() > MaxNamesShown) {
				Shown.Add(FString::Printf(TEXT("%d more"), Names.Num() - MaxNamesShown));
			}
			Notes.Add(FString::Printf(TEXT("%s %s used by more than one label: all but the first get another name"), *JoinWithAnd(Shown),
				Names.Num() == 1 ? TEXT("is") : TEXT("are")));
		}
		const int32 Cut = int32(Algo::CountIf(Built.LabelPoints, [](const FDxfLabelPoint& Point) { return Point.bSpawnAreaCut; }));
		if (Cut > 0) {
			Notes.Add(FString::Printf(TEXT("%s cut to %.0f m (the most a spawner has)"), *USiteImportSubsystem::CountOf(Cut, TEXT("spawn area"),
				TEXT("spawn areas")), SiteImport::MaxSpawnAreaMetres));
		}
		if (Built.LabelTitlesLeftOut > 0) {
			Notes.Add(FString::Printf(TEXT("%s left out as views' titles (named as the area round them, with no mark)"),
				*USiteImportSubsystem::CountOf(Built.LabelTitlesLeftOut, TEXT("text"), TEXT("texts"))));
		}
		return FString::Join(Notes, TEXT("; "));
	}

	/**
	 * What settling the escalators left out, guessed or settled across a gap (SiteImport::ResolveEscalators), the wells cut,
	 * and the stairs left flat, not sure of or left out (SiteImport::ResolveStairs), or empty
	 */
	FString DescribeSettlingNotes(const FSiteImportBuild& Built) {
		const FEscalatorResolveCounts& EscalatorCounts = Built.EscalatorResolveCounts;
		auto ItOrThem = [](int32 Count) { return Count == 1 ? TEXT("it") : TEXT("them"); };
		auto ItsOrTheir = [](int32 Count) { return Count == 1 ? TEXT("its") : TEXT("their"); };
		TArray<FString> Notes;
		if (Built.EscalatorWellsCut > 0) {
			Notes.Add(FString::Printf(TEXT("%s cut out of the slabs over %s"),
				*USiteImportSubsystem::CountOf(Built.EscalatorWellsCut, TEXT("escalator's well"), TEXT("escalators' wells")), ItOrThem(Built.EscalatorWellsCut)));
		}
		const int32 GapCount = EscalatorCounts.GapSlabIndices.Num();
		if (GapCount > 0) {
			const bool bOneFloor = !Built.EscalatorGapFloorName.IsEmpty();
			const FString FloorName = bOneFloor ? Built.EscalatorGapFloorName : FString(TEXT("the floors at their ends"));
			Notes.Add(FString::Printf(TEXT("%s %s (by up to %.2f m from %s middle): taken as reaching %s, check %s direction and the floors' shifts (\"m off\" in the picture)"),
				*USiteImportSubsystem::CountOf(GapCount, TEXT("escalator's landing misses"), TEXT("escalators' landings miss")), *FloorName, EscalatorCounts.MaxGapMetres,
				ItsOrTheir(GapCount), bOneFloor ? TEXT("it") : TEXT("them"), ItsOrTheir(GapCount)));
		}
		if (EscalatorCounts.CopiesLeftOut > 0) {
			Notes.Add(FString::Printf(TEXT("%s drawn on two floors' plans: the upper plan's left out"),
				*USiteImportSubsystem::CountOf(EscalatorCounts.CopiesLeftOut, TEXT("escalator"), TEXT("escalators"))));
		}
		if (EscalatorCounts.InnerOutlinesLeftOut > 0) {
			Notes.Add(FString::Printf(TEXT("%s inside another escalator's left out"),
				*USiteImportSubsystem::CountOf(EscalatorCounts.InnerOutlinesLeftOut, TEXT("outline"), TEXT("outlines"))));
		}
		if (EscalatorCounts.DirectionGuesses > 0) {
			Notes.Add(FString::Printf(TEXT("%s with no other floor at either end: placed going up from one end, check %s after Generate (\"direction?\" in the picture)"),
				*USiteImportSubsystem::CountOf(EscalatorCounts.DirectionGuesses, TEXT("escalator"), TEXT("escalators")), ItOrThem(EscalatorCounts.DirectionGuesses)));
		}
		const FStairResolveCounts& StairCounts = Built.StairResolveCounts;
		if (StairCounts.LeftFlat > 0) {
			Notes.Add(FString::Printf(TEXT("%s with no higher floor or landing at either end: laid flat, check %s after Generate (\"direction?\" in the picture)"),
				*USiteImportSubsystem::CountOf(StairCounts.LeftFlat, TEXT("stair"), TEXT("stairs")), ItOrThem(StairCounts.LeftFlat)));
		}
		if (StairCounts.DirectionUncertain > 0) {
			Notes.Add(FString::Printf(TEXT("%s under a floor drawn over %s opening: check which way %s (\"direction?\" in the picture)"),
				*USiteImportSubsystem::CountOf(StairCounts.DirectionUncertain, TEXT("stair"), TEXT("stairs")), ItsOrTheir(StairCounts.DirectionUncertain),
				StairCounts.DirectionUncertain == 1 ? TEXT("it runs") : TEXT("they run")));
		}
		if (StairCounts.CopiesLeftOut > 0) {
			Notes.Add(FString::Printf(TEXT("%s drawn on two floors' plans: the upper plan's left out"),
				*USiteImportSubsystem::CountOf(StairCounts.CopiesLeftOut, TEXT("stair"), TEXT("stairs"))));
		}
		if (StairCounts.InnerOutlinesLeftOut > 0) {
			Notes.Add(FString::Printf(TEXT("%s inside another stair's left out (treads, landings)"),
				*USiteImportSubsystem::CountOf(StairCounts.InnerOutlinesLeftOut, TEXT("outline"), TEXT("outlines"))));
		}
		return FString::Join(Notes, TEXT("; "));
	}

	/**
	 * The floor (its area's name) every escalator settled across a gap misses, if they all miss one; empty if several or
	 * none, or without areas. Before the wells are cut: GapSlabIndices index the slabs as they were then
	 */
	FString GetGapFloorName(const FSiteImportBuild& Built, TConstArrayView<FImportArea> Areas) {
		TSet<int32> GapAreaIndices;
		for (const int32 SlabIndex : Built.EscalatorResolveCounts.GapSlabIndices) {
			GapAreaIndices.Add(Built.SlabAreaIndices.IsValidIndex(SlabIndex) ? Built.SlabAreaIndices[SlabIndex] : INDEX_NONE);
		}
		const int32 OnlyAreaIndex = GapAreaIndices.Num() == 1 ? *GapAreaIndices.CreateConstIterator() : INDEX_NONE;
		return Areas.IsValidIndex(OnlyAreaIndex) ? Areas[OnlyAreaIndex].Name : FString();
	}

	/**
	 * Cuts the settled escalators' wells out of the slabs over them (SiteImport::CutEscalatorWells), every floor's: the
	 * slabs' floors and height flags follow their pieces (SlabSourceIndices: which slab each is a piece of), and the
	 * floors' slab counts and other heights are counted again. False (OutMessage says why) if that would make too many slabs
	 */
	bool CutEscalatorWellsInBuild(FSiteImportBuild& Out, FString& OutMessage) {
		const int32 MaxSlabs = SiteImport::MaxSlabsPerFloor * FMath::Max(1, Out.Floors.Num());
		FEscalatorWellsResult WellsResult = SiteImport::CutEscalatorWells(Out.Slabs, Out.Objects, MaxSlabs);
		if (WellsResult.bTooMany) {
			OutMessage = FString::Printf(TEXT("The escalators' wells would cut the slabs into more than %d pieces: give the Escalators role only to layers of escalators' outlines"),
				MaxSlabs);
			return false;
		}
		Out.EscalatorWellsCut = WellsResult.WellsCut;
		if (WellsResult.SlabsCut == 0) {
			return true;
		}
		TArray<int32> SlabAreaIndices;
		TArray<bool> SlabAtOtherHeightFlags;
		for (const int32 Source : WellsResult.SourceSlabIndices) {
			SlabAreaIndices.Add(Out.SlabAreaIndices.IsValidIndex(Source) ? Out.SlabAreaIndices[Source] : INDEX_NONE);
			SlabAtOtherHeightFlags.Add(Out.SlabAtOtherHeightFlags.IsValidIndex(Source) && Out.SlabAtOtherHeightFlags[Source]);
		}
		Out.Slabs = MoveTemp(WellsResult.Slabs);
		Out.SlabSourceIndices = MoveTemp(WellsResult.SourceSlabIndices);
		Out.SlabAreaIndices = MoveTemp(SlabAreaIndices);
		Out.SlabAtOtherHeightFlags = MoveTemp(SlabAtOtherHeightFlags);
		for (FSiteImportFloor& Floor : Out.Floors) {
			Floor.SlabCount = 0;
			Floor.OtherHeightSlabCount = 0;
			Floor.OtherSlabHeights.Reset();
			for (int32 SlabIndex = 0; SlabIndex < Out.Slabs.Num(); ++SlabIndex) {
				if (Out.SlabAreaIndices[SlabIndex] != Floor.AreaIndex) {
					continue;
				}
				++Floor.SlabCount;
				if (Out.SlabAtOtherHeightFlags[SlabIndex]) {
					++Floor.OtherHeightSlabCount;
					const FWallBox& Slab = Out.Slabs[SlabIndex];
					Floor.OtherSlabHeights.AddUnique(Slab.BottomCentre.Z + Slab.Size.Z);
				}
			}
			Floor.OtherSlabHeights.Sort();
		}
		return true;
	}

	/** Most distance (metres) from the world centre to a corner of any of the walls */
	double GetReachMetres(TConstArrayView<FWallBox> Walls) {
		double Reach = 0.0;
		for (const FWallBox& Wall : Walls) {
			Reach = FMath::Max(Reach, FVector2D(Wall.BottomCentre.X, Wall.BottomCentre.Y).Size() + FVector2D(Wall.Size.X, Wall.Size.Y).Size() * 0.5);
		}
		return Reach;
	}


	/** The four corners of a box's footprint (cm), turned by its yaw about its centre, at height Z (cm) */
	void AddFootprint(const FWallBox& Box, double Z, TArray<FVector>& OutCorners) {
		for (const FVector2D& Corner : Box.GetFootprintCorners()) {
			OutCorners.Add(FVector(Corner * 100.0, Z));
		}
	}

	/** The refusal when areas are marked but none is a top view, or empty */
	FString NoTopAreaMessage(const TArray<FImportArea>& Areas, int32 ImportArea) {
		return SiteImport::HasAreasButNoTop(Areas, ImportArea) ? FString(TEXT("Mark the plan to make walls from as a Top view (Choose areas)")) : FString();
	}

	/** Walls from a picture (SiteImport::BuildWallsFromImage). False, with OutMessage, if they can't or shouldn't be placed */
	bool BuildPictureWalls(const FGrayImage& Picture, const FFloorplanSettings& Settings, const FVector2D& PlanSize, FString& OutMessage, FSiteImportBuild& Out) {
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

	/**
	 * Walls from a DXF drawing (SiteImport::BuildWallsFromDxf). False, with OutMessage, if they can't or shouldn't be
	 * placed; bOutNoWalls then says whether only for want of wall lines (a floor of objects only may still be built)
	 */
	bool BuildDrawingWalls(const FDxfDrawing& Drawing, const FDxfSettings& Settings, FString& OutMessage, FSiteImportBuild& Out, bool& bOutNoWalls) {
		bOutNoWalls = false;
		OutMessage = NoTopAreaMessage(Settings.Areas, Settings.ImportArea);
		if (!OutMessage.IsEmpty()) {
			return false;
		}
		// Before the size checks: no wall line in the keep area has no size, and isn't a units problem
		if (Settings.KeepArea.bIsValid && !SiteImport::GetDxfPlanBounds(Drawing, Settings).bIsValid) {
			OutMessage = FString::Printf(TEXT("No wall lines inside the %s: draw it again, give its wall layers the Walls role, or press Whole floorplan"), SiteImport::GetKeepAreaName(Settings.Areas));
			bOutNoWalls = true;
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
			OutMessage = TEXT("The wall layers' lines are too dense to compare: set the layers that aren't walls (hatching) to Ignore, or check the units");
			return false;
		}
		if (Result.bTooManyWalls) {
			OutMessage = FString::Printf(TEXT("That would make more than %d walls: set the layers that aren't walls to Ignore, or raise Ignore lines shorter than"),
				USiteImportSubsystem::MaxWalls);
			return false;
		}
		if (Result.Walls.IsEmpty()) {
			OutMessage = Settings.KeepArea.bIsValid ? FString::Printf(TEXT("No walls inside the %s: draw it again, or press Whole floorplan"), SiteImport::GetKeepAreaName(Settings.Areas))
				: FString(TEXT("No walls found: give the layers the walls are drawn on the Walls role"));
			bOutNoWalls = true;
			return false;
		}
		Out.Walls = MoveTemp(Result.Walls);
		Out.PlanSize = PlanSize;
		Out.Summary = FString::Printf(TEXT("on a %.0f x %.0f m plan (%d from pairs of lines, %d from single lines%s%s)"),
			PlanSize.Y, PlanSize.X, Result.PairedWalls, Result.SingleLineWalls,
			Settings.ExcludedBlocks.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", %d blocks left out"), Settings.ExcludedBlocks.Num()),
			Settings.KeepArea.bIsValid ? *FString::Printf(TEXT(", inside the %s"), SiteImport::GetKeepAreaName(Settings.Areas)) : TEXT(""));
		Out.FewerWallsHint = TEXT("set layers that aren't walls to Ignore");
		Out.ScaleSetting = TEXT("units");
		return true;
	}

	/** The end of Generate's message: what was replaced, and warnings */
	void AppendPlacementNotes(FString& Message, const FSiteImportBuild& Built, int32 Placed, int32 Removed) {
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

void USiteImportSubsystem::MarkLayoutChanged() const {
	// The floorplan is saved with the layout but isn't undoable: changing it still needs saving (loading marks it saved after)
	if (ULayoutUndoRedoSystem* Undo = GetUndoRedo()) {
		Undo->MarkChanged();
	}
}

bool USiteImportSubsystem::OpenFileDialog(FString& OutPath, FString& OutError) const {
	// The extensions SiteImport::CheckFloorplanFile reads; "All files" lets a PDF or DWG through, so LoadFloorplan can
	// say what to do with it
	// A missing folder (e.g. deleted in an install) just opens where Windows would
	const FString StartFolder = GetFloorplanDirectory();
	return FileDialogs::OpenFile(GetWorld(), TEXT("Open floorplan"),
		TEXT("Floorplans (*.png, *.jpg, *.bmp, *.dxf)\0*.png;*.jpg;*.jpeg;*.bmp;*.dxf\0All files (*.*)\0*.*\0"),
		IFileManager::Get().DirectoryExists(*StartFolder) ? StartFolder : FString(), OutPath, OutError);
}

FString USiteImportSubsystem::GetFloorplanDirectory() {
	// Must match the RuntimeDependencies folder in LayoutEditor.Build.cs, which puts it in the .exe
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Floorplans"));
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
	MarkLayoutChanged();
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
	ResetAlignmentGeometryCaches();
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
		// A new drawing: its own units, all of it kept, its layers' roles guessed
		DrawingSettings.Units = -1;
		DrawingSettings.WallLayers.Reset();
		DrawingSettings.LayerRoles.Reset();
		DrawingSettings.bHasLayerRoles = false;
		DrawingSettings.bHasOrigin = false;
		DrawingSettings.bUseDrawingOrigin = false;
		DrawingSettings.KeepArea = FBox2D(ForceInit);
		DrawingSettings.Areas.Reset();
		DrawingSettings.ImportArea = INDEX_NONE;
	}
	// New or dropped: its likely door and furniture blocks left out, its layers' likely roles (an older layout's wall layers
	// kept as Walls), and its origin fixed on the wall layers, so changing roles later doesn't move the plan
	if (!InSettings || bSettingsDropped) {
		DrawingSettings.ExcludedBlocks = SiteImport::GuessExcludedBlocks(Drawing);
	}
	if (DrawingSettings.bHasLayerRoles && DrawingSettings.WallLayers.IsEmpty() && DrawingSettings.LayerRoles.IsEmpty()) {
		DrawingSettings.bHasLayerRoles = false;	// roles never chosen (a damaged file): guessed again
	}
	SiteImport::InitLayerRoles(Drawing, DrawingSettings);
	if (!DrawingSettings.bHasOrigin) {
		DrawingSettings.Origin = SiteImport::GetDxfWallLayersCentre(Drawing, DrawingSettings);
		DrawingSettings.bHasOrigin = true;
	}
	DrawingSettings.Sanitize();
	if (!Drawing.IsEmpty()) {
		SiteImport::ApplySectionLevelHeights(DrawingSettings.Areas, GetDrawingMetresPerUnit());
	}
	RasterizeDrawing();
	RebuildOverview();
	MarkPreviewDirty();
	++FloorplanRevision;
	ResetAlignmentGeometryCaches();
}

void USiteImportSubsystem::SetDrawingSettings(const FDxfSettings& NewSettings) {
	MarkLayoutChanged();
	FDxfSettings Sanitized = NewSettings;
	Sanitized.Sanitize();
	// Floors whose heights are from section levels follow them (also when the units changed): before comparing, so the
	// preview does too. Not without the drawing (a layout's settings applied before its drawing is read, or one that
	// can't be read): its file's units aren't known, and the heights as saved are kept
	if (bIsDrawing && !Drawing.IsEmpty()) {
		SiteImport::ApplySectionLevelHeights(Sanitized.Areas, SiteImport::GetMetresPerUnit(SiteImport::GetEffectiveUnits(Drawing, Sanitized)));
	}
	const bool bRedraw = SiteImport::ChangesDrawingPicture(DrawingSettings, Sanitized);
	const bool bChanged = !(GetBuildKey(Sanitized) == GetBuildKey(DrawingSettings));
	DrawingSettings = MoveTemp(Sanitized);
	if (bIsDrawing && bRedraw) {
		RasterizeDrawing();
	} else if (bIsDrawing) {
		UpdateUnderlay();	// a floor moved, or the floors changed
	}
	if (bChanged) {
		MarkPreviewDirty();
	}
}

void USiteImportSubsystem::CentreDrawingOnWallLayers() {
	MarkLayoutChanged();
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
	// Marked changed by SetDrawingSettings / SetSettings (or ClearAreas), only once the area is accepted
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
	EditAreas([Index](TArray<FImportArea>& Areas, int32& ImportArea) { SiteImport::RemoveImportArea(Areas, Index, ImportArea); });
}

void USiteImportSubsystem::SetImportArea(int32 Index) {
	if (GetAreas().IsValidIndex(Index) && GetAreas()[Index].Kind == EImportAreaKind::Top) {
		EditAreas([Index](TArray<FImportArea>&, int32& ImportArea) { ImportArea = Index; });
	}
}

bool USiteImportSubsystem::SetFloorHeight(int32 Index, double Metres) {
	if (!GetAreas().IsValidIndex(Index)) {
		return false;
	}
	FImportArea Changed = GetAreas()[Index];
	Changed.FloorHeight = Metres;
	Changed.UnlinkFromLevel();	// typed: no longer a section level's
	return SetArea(Index, Changed);
}

bool USiteImportSubsystem::SetFloorShift(int32 Index, const FVector2D& Metres) {
	if (!GetAreas().IsValidIndex(Index)) {
		return false;
	}
	FImportArea Changed = GetAreas()[Index];
	Changed.Shift = Metres;
	return SetArea(Index, Changed);
}

FVector2D USiteImportSubsystem::GetPlanMetresPerSourceUnit() const {
	if (!HasFloorplan()) {
		return FVector2D::ZeroVector;
	}
	return bIsDrawing ? SiteImport::GetDrawingMetresPerSourceUnit(GetDrawingMetresPerUnit()) : SiteImport::GetPictureMetresPerSourceUnit(GetPlanSizeMetres());
}

const FFloorAlignmentGeometry& USiteImportSubsystem::GetAlignmentGeometry(int32 TopAreaIndex) const {
	static const FFloorAlignmentGeometry None;
	const TArray<FImportArea>& Areas = GetAreas();
	if (!bIsDrawing || !SiteImport::IsFloorArea(Areas, TopAreaIndex) || TopAreaIndex >= AlignmentGeometryCaches.Num()) {
		return None;
	}
	// Found again only when that area's box, the units or the drawing changed: the panel asks every frame, for two plans
	FAlignmentGeometryCache& Cache = AlignmentGeometryCaches[TopAreaIndex];
	const double MetresPerUnit = GetDrawingMetresPerUnit();
	if (Cache.FloorplanRevision != FloorplanRevision || Cache.MetresPerUnit != MetresPerUnit || !SiteImport::IsSameBox(Cache.Geometry.Box, Areas[TopAreaIndex].Box)) {
		Cache.Geometry = SiteImport::FindAlignmentGeometry(Drawing, Areas[TopAreaIndex].Box, MetresPerUnit);
		Cache.FloorplanRevision = FloorplanRevision;
		Cache.MetresPerUnit = MetresPerUnit;
	}
	return Cache.Geometry;
}

void USiteImportSubsystem::ResetAlignmentGeometryCaches() {
	for (FAlignmentGeometryCache& Cache : AlignmentGeometryCaches) {
		Cache = FAlignmentGeometryCache();
	}
}

bool USiteImportSubsystem::SnapToAlignmentPoint(int32 TopAreaIndex, const FVector2D& Point, double ToleranceUnits, FVector2D& OutPoint) const {
	return SiteImport::SnapToAlignmentPoint(Drawing, GetAlignmentGeometry(TopAreaIndex), Point, ToleranceUnits, OutPoint);
}

bool USiteImportSubsystem::AlignFloor(int32 FloorIndex, const FVector2D& PointOnFloor, int32 ReferenceFloorIndex, const FVector2D& PointOnReference,
	FString& OutMessage) {
	const TArray<FImportArea>& Areas = GetAreas();
	if (!SiteImport::IsFloorArea(Areas, FloorIndex) || !SiteImport::IsFloorArea(Areas, ReferenceFloorIndex)) {
		OutMessage = TEXT("Both points must be on floors (Top views)");
		return false;
	}
	if (FloorIndex == ReferenceFloorIndex) {
		OutMessage = FString::Printf(TEXT("Both points are on %s: click the same point on another floor's plan"), *Areas[FloorIndex].Name);
		return false;
	}
	if (!Areas[FloorIndex].Box.IsInsideOrOn(PointOnFloor) || !Areas[ReferenceFloorIndex].Box.IsInsideOrOn(PointOnReference)) {
		OutMessage = TEXT("Each point must be inside its floor's box");
		return false;
	}
	const FVector2D MetresPerSourceUnit = GetPlanMetresPerSourceUnit();
	const FVector2D Shift = SiteImport::GetAlignedShift(Areas[ReferenceFloorIndex].Shift, PointOnFloor, PointOnReference, MetresPerSourceUnit);
	if (MetresPerSourceUnit.IsZero() || Shift.ContainsNaN() || Shift.GetAbsMax() > SiteImport::MaxFloorShiftMetres) {
		OutMessage = FString::Printf(TEXT("That would shift %s more than %.0f m: are both points the same place?"), *Areas[FloorIndex].Name,
			SiteImport::MaxFloorShiftMetres);
		return false;
	}
	// Copied: setting the shift replaces the areas
	const FString FloorName = Areas[FloorIndex].Name, ReferenceName = Areas[ReferenceFloorIndex].Name;
	const FVector2D Was = Areas[FloorIndex].Shift;
	if (!SetFloorShift(FloorIndex, Shift)) {
		OutMessage = FString::Printf(TEXT("%s couldn't be shifted"), *FloorName);
		return false;
	}
	OutMessage = FString::Printf(TEXT("%s shifted %.2f, %.2f m (was %.2f, %.2f): lined up with %s at the points clicked"), *FloorName, Shift.X, Shift.Y, Was.X, Was.Y,
		*ReferenceName);
	return true;
}

FVector2D USiteImportSubsystem::GetFloorOffsetOntoPlan(int32 FloorIndex, int32 ReferenceFloorIndex) const {
	const TArray<FImportArea>& Areas = GetAreas();
	if (!SiteImport::IsFloorArea(Areas, FloorIndex) || !SiteImport::IsFloorArea(Areas, ReferenceFloorIndex)) {
		return FVector2D::ZeroVector;
	}
	return SiteImport::GetShiftOffsetInSourceUnits(Areas[FloorIndex].Shift, Areas[ReferenceFloorIndex].Shift, GetPlanMetresPerSourceUnit());
}

double USiteImportSubsystem::GetDrawingMetresPerUnit() const {
	return bIsDrawing ? SiteImport::GetMetresPerUnit(SiteImport::GetEffectiveUnits(Drawing, DrawingSettings)) : 0.0;
}

TConstArrayView<FSectionLine> USiteImportSubsystem::GetSectionLines(int32 SideAreaIndex) const {
	const TArray<FImportArea>& Areas = GetAreas();
	if (!bIsDrawing || !Areas.IsValidIndex(SideAreaIndex) || Areas[SideAreaIndex].Kind != EImportAreaKind::Side) {
		return TConstArrayView<FSectionLine>();
	}
	return GetSectionLinesInBox(Areas[SideAreaIndex].Box);
}

TConstArrayView<FSectionLine> USiteImportSubsystem::GetSectionLinesInBox(const FBox2D& Box) const {
	// Found again only when another side area is asked for, its box changed or the drawing was replaced: the panel asks every frame
	if (SectionLinesRevision != FloorplanRevision || !SiteImport::IsSameBox(SectionLinesBox, Box)) {
		SectionLines = SiteImport::FindSectionLines(Drawing, Box);
		SectionLinesBox = Box;
		SectionLinesRevision = FloorplanRevision;
	}
	return SectionLines;
}

bool USiteImportSubsystem::SnapToSectionLine(int32 SideAreaIndex, const FVector2D& Point, double ToleranceUnits, double& OutY) const {
	return SiteImport::SnapToSectionLine(GetSectionLines(SideAreaIndex), Point, ToleranceUnits, GetDrawingMetresPerUnit(), OutY);
}

int32 USiteImportSubsystem::AddSectionLevel(int32 SideAreaIndex, double Y, TArray<int32>* OutLinkedFloors) {
	if (!bIsDrawing || !GetAreas().IsValidIndex(SideAreaIndex)) {
		return INDEX_NONE;
	}
	FImportArea Changed = GetAreas()[SideAreaIndex];
	const int32 LevelIndex = SiteImport::AddSectionLevel(Changed, Y, GetDrawingMetresPerUnit());
	if (LevelIndex == INDEX_NONE || !SetArea(SideAreaIndex, Changed)) {
		return INDEX_NONE;
	}
	const TArray<int32> Linked = LinkFloorsToShapeLevels();
	if (OutLinkedFloors) {
		*OutLinkedFloors = Linked;
	}
	return LevelIndex;
}

void USiteImportSubsystem::RemoveSectionLevel(int32 SideAreaIndex, int32 LevelIndex) {
	if (GetAreas().IsValidIndex(SideAreaIndex) && GetAreas()[SideAreaIndex].SectionLevels.IsValidIndex(LevelIndex)) {
		const double MetresPerUnit = GetDrawingMetresPerUnit();
		EditAreas([SideAreaIndex, LevelIndex, MetresPerUnit](TArray<FImportArea>& Areas, int32&) {
			SiteImport::RemoveSectionLevel(Areas, SideAreaIndex, LevelIndex, MetresPerUnit);
		});
	}
}

bool USiteImportSubsystem::SetSectionDatum(int32 SideAreaIndex, int32 LevelIndex, double Metres) {
	if (!GetAreas().IsValidIndex(SideAreaIndex) || !GetAreas()[SideAreaIndex].SectionLevels.IsValidIndex(LevelIndex)) {
		return false;
	}
	FImportArea Changed = GetAreas()[SideAreaIndex];
	Changed.DatumLevelIndex = LevelIndex;
	Changed.DatumHeight = Metres;
	return SetArea(SideAreaIndex, Changed);
}

bool USiteImportSubsystem::SetFloorHeightFromLevel(int32 TopAreaIndex, int32 SideAreaIndex, int32 LevelIndex) {
	const TArray<FImportArea>& Areas = GetAreas();
	if (!Areas.IsValidIndex(TopAreaIndex) || Areas[TopAreaIndex].Kind != EImportAreaKind::Top) {
		return false;
	}
	FImportArea Changed = Areas[TopAreaIndex];
	if (SideAreaIndex == INDEX_NONE) {
		Changed.UnlinkFromLevel();
	} else if (bIsDrawing && Areas.IsValidIndex(SideAreaIndex) && Areas[SideAreaIndex].Kind == EImportAreaKind::Side
		&& Areas[SideAreaIndex].SectionLevels.IsValidIndex(LevelIndex)) {
		Changed.HeightFrom.SideAreaIndex = SideAreaIndex;
		Changed.HeightFrom.LevelIndex = LevelIndex;
	} else {
		return false;
	}
	return SetArea(TopAreaIndex, Changed);
}

double USiteImportSubsystem::GetSectionLevelHeight(int32 SideAreaIndex, int32 LevelIndex) const {
	const TArray<FImportArea>& Areas = GetAreas();
	return Areas.IsValidIndex(SideAreaIndex) ? SiteImport::GetSectionLevelHeight(Areas[SideAreaIndex], LevelIndex, GetDrawingMetresPerUnit()) : 0.0;
}

FSectionFit USiteImportSubsystem::GetSectionFit(int32 SideAreaIndex) const {
	const TArray<FImportArea>& Areas = GetAreas();
	if (!bIsDrawing || Drawing.IsEmpty() || !Areas.IsValidIndex(SideAreaIndex) || Areas[SideAreaIndex].Kind != EImportAreaKind::Side) {
		return FSectionFit();
	}
	// Worked out again only when what the fits read or the drawing changed: the panel asks every frame
	FDxfSettings Key = GetSectionFitKey(DrawingSettings);
	if (SectionFitsRevision != FloorplanRevision || !(SectionFitsKey == Key)) {
		SectionFits.Reset();
		SectionFits.SetNum(Areas.Num());
		SectionFitsKey = MoveTemp(Key);
		SectionFitsRevision = FloorplanRevision;
	}
	TOptional<FSectionFit>& Fit = SectionFits[SideAreaIndex];
	if (!Fit.IsSet()) {
		Fit = SiteImport::FitSectionDirection(Drawing, DrawingSettings, SideAreaIndex, GetSectionLines(SideAreaIndex));
	}
	return Fit.GetValue();
}

bool USiteImportSubsystem::SetSectionDirection(int32 SideAreaIndex, ESectionDirection Direction, TArray<int32>* OutLinkedFloors) {
	const TArray<FImportArea>& Areas = GetAreas();
	if (!bIsDrawing || !Areas.IsValidIndex(SideAreaIndex) || Areas[SideAreaIndex].Kind != EImportAreaKind::Side) {
		return false;
	}
	FImportArea Changed = Areas[SideAreaIndex];
	Changed.SectionDirection = Direction;
	if (!SetArea(SideAreaIndex, Changed)) {
		return false;
	}
	const TArray<int32> Linked = LinkFloorsToShapeLevels();
	if (OutLinkedFloors) {
		*OutLinkedFloors = Linked;
	}
	return true;
}

FShapeLevelMatches USiteImportSubsystem::MatchShapesToLevels() const {
	if (!bIsDrawing || Drawing.IsEmpty()) {
		return FShapeLevelMatches();
	}
	const TArray<FImportArea>& Areas = DrawingSettings.Areas;
	return SiteImport::MatchShapesToLevels(Drawing, DrawingSettings, [this, &Areas](int32 SideAreaIndex) { return GetSectionLinesInBox(Areas[SideAreaIndex].Box); });
}

TArray<int32> USiteImportSubsystem::LinkFloorsToShapeLevels() {
	TArray<int32> LinkedFloors;
	if (!bIsDrawing || Drawing.IsEmpty()) {
		return LinkedFloors;
	}
	const FShapeLevelMatches ShapeLevelMatches = MatchShapesToLevels();
	if (ShapeLevelMatches.IsEmpty()) {
		return LinkedFloors;
	}
	const TArray<FImportArea>& Areas = DrawingSettings.Areas;
	auto HasNoHeightYet = [](const FImportArea& Area) {
		return !Area.IsHeightFromLevel() && FMath::Abs(Area.FloorHeight) < SiteImport::MinSlabFloorHeightMetres;
	};
	// The levels other floors have, linked or at their heights: never given to another floor
	TArray<FSectionLevelLink> TakenLevels;
	TArray<double> TakenHeights;
	for (const FImportArea& Area : Areas) {
		if (Area.Kind == EImportAreaKind::Top && !HasNoHeightYet(Area)) {
			TakenHeights.Add(Area.FloorHeight);
			if (Area.IsHeightFromLevel()) {
				TakenLevels.Add(Area.HeightFrom);
			}
		}
	}
	TArray<TPair<int32, FSectionLevelLink>> Links;
	for (int32 Index = 0; Index < Areas.Num(); ++Index) {
		if (Areas[Index].Kind != EImportAreaKind::Top || !HasNoHeightYet(Areas[Index])) {
			continue;
		}
		const FSectionLevelLink Level = SiteImport::FindLargestShapeLevel(Drawing, DrawingSettings, ShapeLevelMatches, Index, TakenLevels, TakenHeights);
		if (Level.IsSet()) {
			Links.Emplace(Index, Level);
			TakenLevels.Add(Level);
			TakenHeights.Add(GetSectionLevelHeight(Level.SideAreaIndex, Level.LevelIndex));
			LinkedFloors.Add(Index);
		}
	}
	if (!Links.IsEmpty()) {
		EditAreas([&Links](TArray<FImportArea>& Edited, int32&) {
			for (const TPair<int32, FSectionLevelLink>& Link : Links) {
				Edited[Link.Key].HeightFrom = Link.Value;
			}
		});
	}
	return LinkedFloors;
}

FVector USiteImportSubsystem::GetFloorOffsetCm(int32 AreaIndex) const {
	const TArray<FImportArea>& Areas = GetAreas();
	return Areas.IsValidIndex(AreaIndex) ? SiteImport::GetFloorOffsetMetres(Areas[AreaIndex]) * 100.0 : FVector::ZeroVector;
}

double USiteImportSubsystem::GetMainPictureZ() const {
	return GetFloorOffsetCm(GetImportArea()).Z + AFloorplanUnderlay::HeightAboveGround;
}

FString USiteImportSubsystem::CountOf(int32 Count, const TCHAR* One, const TCHAR* Many) {
	return FString::Printf(TEXT("%d %s"), Count, Count == 1 ? One : Many);
}

FString USiteImportSubsystem::DescribeFloor(const FSiteImportFloor& Floor) {
	FString OtherHeights;
	if (Floor.OtherHeightSlabCount > 0) {
		OtherHeights = FString::Printf(TEXT(", %d at %s"), Floor.OtherHeightSlabCount, *JoinHeights(Floor.OtherSlabHeights));
	}
	const TCHAR* Source = Floor.bSlabsFromDrawing && Floor.bSlabUnderWalls ? TEXT("Floors layers and under its walls")
		: Floor.bSlabsFromDrawing ? TEXT("Floors layers") : TEXT("under its walls");
	const FString SlabsText = Floor.SlabCount == 0 ? FString()
		: FString::Printf(TEXT(", %s (%s%s)"), *CountOf(Floor.SlabCount, TEXT("slab"), TEXT("slabs")), Source, *OtherHeights);
	TArray<FString> Counts = { CountOf(Floor.WallCount, TEXT("wall"), TEXT("walls")) };
	Counts.Append(FormatObjectCounts(Floor.ObjectCounts));
	Counts.Append(FormatLabelCounts(Floor.SpawnerCount, Floor.WaypointCount));
	return FString::Printf(TEXT("%s%s%s: %s%s"), *Floor.Name, Floor.Name.IsEmpty() ? TEXT("") : TEXT(" "), *SiteImport::FormatFloorHeight(Floor.FloorHeight),
		*FString::Join(Counts, TEXT(", ")), *SlabsText);
}

FString USiteImportSubsystem::GetPreviewCountsText() const {
	return DescribeBuildCounts(Preview);
}


ESiteImportObjectKind USiteImportSubsystem::GetObjectKind(const FDxfObject& Object) {
	switch (Object.Role) {
	case EDxfLayerRole::Barriers: return ESiteImportObjectKind::Barrier;
	case EDxfLayerRole::Pillars: return Object.bRound ? ESiteImportObjectKind::Pillar : ESiteImportObjectKind::Box;
	case EDxfLayerRole::Gantries: return Object.bAccessible ? ESiteImportObjectKind::AccessibleGantry : ESiteImportObjectKind::Gantry;
	case EDxfLayerRole::Stairs: return ESiteImportObjectKind::Stair;
	case EDxfLayerRole::Escalators:
		// Narrower than two lanes fit: one (a two-lane escalator would be widened to fit them, past what's drawn)
		return Object.Box.Size.Y * 100.0 < UCrowdZoneSubsystem::MinWidthFor(2) ? ESiteImportObjectKind::SingleLaneEscalator : ESiteImportObjectKind::Escalator;
	default: return ESiteImportObjectKind::Box;
	}
}

const TCHAR* USiteImportSubsystem::GetObjectTypeName(ESiteImportObjectKind Kind) {
	switch (Kind) {
	case ESiteImportObjectKind::Barrier: return TEXT("Barrier");
	case ESiteImportObjectKind::Pillar: return TEXT("Pillar");
	case ESiteImportObjectKind::Box: return TEXT("Box");
	case ESiteImportObjectKind::Gantry: return TEXT("Gantry");
	case ESiteImportObjectKind::AccessibleGantry: return TEXT("Gantry (accessible)");
	case ESiteImportObjectKind::Escalator: return TEXT("Escalator (2 lanes)");
	case ESiteImportObjectKind::SingleLaneEscalator: return TEXT("Escalator (1 lane)");
	case ESiteImportObjectKind::Stair: return TEXT("Box");
	}
	return TEXT("Box");
}

FSiteImportObjectCounts USiteImportSubsystem::CountObjectsByKind(TConstArrayView<FDxfObject> Objects) {
	FSiteImportObjectCounts Counts;
	for (const FDxfObject& Object : Objects) {
		Counts.Add(GetObjectKind(Object));
	}
	return Counts;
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
	Preview = FSiteImportBuild();
	PreviewCorners.Reset();
	PreviewOverviewCorners.Reset();
	PreviewSlabCorners.Reset();
	PreviewSlabOverviewCorners.Reset();
	PreviewSlabLabels.Reset();
	PreviewObjectLabels.Reset();
	PreviewObjectCorners.Reset();
	PreviewObjectOverviewCorners.Reset();
	PreviewLabelPointCorners.Reset();
	PreviewLabelPointOverviewCorners.Reset();
	PreviewMessage.Reset();
	bPreviewOk = false;
	if (!HasFloorplan()) {
		return;
	}
	const double StartTime = FPlatformTime::Seconds();
	bPreviewOk = BuildFloors(PreviewMessage, Preview);
	if (!bPreviewOk) {
		Preview = FSiteImportBuild();
		return;
	}
	PreviewMessage = FString::Printf(TEXT("%s %s"), *DescribeBuildCounts(Preview), *Preview.Summary);
	const FString SettlingNotes = DescribeSettlingNotes(Preview);
	if (!SettlingNotes.IsEmpty()) {
		PreviewMessage += FString::Printf(TEXT(". %s"), *SettlingNotes);
	}
	const FString LabelPointNotes = DescribeLabelPointNotes(Preview);
	if (!LabelPointNotes.IsEmpty()) {
		PreviewMessage += FString::Printf(TEXT(". %s"), *LabelPointNotes);
	}
	// Footprints just above each floor (slabs: at their tops), and in the picker on the plan each floor is drawn on
	PreviewCorners.Reserve(Preview.Walls.Num() * 4);
	for (const FWallBox& Wall : Preview.Walls) {
		AddFootprint(Wall, Wall.BottomCentre.Z * 100.0 + AFloorplanUnderlay::HeightAboveGround, PreviewCorners);
	}
	for (const FWallBox& Slab : Preview.Slabs) {
		AddFootprint(Slab, (Slab.BottomCentre.Z + Slab.Size.Z) * 100.0 + AFloorplanUnderlay::HeightAboveGround, PreviewSlabCorners);
	}
	for (const FDxfObject& Object : Preview.Objects) {
		AddFootprint(Object.Box, Object.Box.BottomCentre.Z * 100.0 + AFloorplanUnderlay::HeightAboveGround, PreviewObjectCorners);
	}
	for (const FDxfLabelPoint& Point : Preview.LabelPoints) {
		FWallBox Footprint;
		Footprint.BottomCentre = Point.Location;
		Footprint.Size = Point.HasSpawnArea() ? FVector(Point.SpawnArea, 0.0) : FVector(PreviewLabelPointSquareMetres, PreviewLabelPointSquareMetres, 0.0);
		Footprint.Yaw = Point.Yaw;
		AddFootprint(Footprint, Point.Location.Z * 100.0 + AFloorplanUnderlay::HeightAboveGround, PreviewLabelPointCorners);
	}
	auto ToOverview = [this](const TArray<FVector>& Corners, const TArray<int32>& AreaIndices, TArray<FVector2D>& Out) {
		Out.Reserve(Corners.Num());
		for (int32 Index = 0; Index < Corners.Num(); ++Index) {
			const int32 AreaIndex = AreaIndices.IsValidIndex(Index / 4) ? AreaIndices[Index / 4] : INDEX_NONE;
			Out.Add(SourceToOverview(WorldToSourceUnshifted(Corners[Index] - GetFloorOffsetCm(AreaIndex))));
		}
	};
	ToOverview(PreviewCorners, Preview.WallAreaIndices, PreviewOverviewCorners);
	ToOverview(PreviewSlabCorners, Preview.SlabAreaIndices, PreviewSlabOverviewCorners);
	ToOverview(PreviewObjectCorners, Preview.ObjectAreaIndices, PreviewObjectOverviewCorners);
	ToOverview(PreviewLabelPointCorners, Preview.LabelPointAreaIndices, PreviewLabelPointOverviewCorners);
	// The middle of box N's corners in the overview picture
	auto OverviewCentre = [](const TArray<FVector2D>& Corners, int32 BoxIndex) {
		FVector2D Centre = FVector2D::ZeroVector;
		for (int32 Corner = 0; Corner < 4; ++Corner) {
			Centre += Corners[BoxIndex * 4 + Corner] * 0.25;
		}
		return Centre;
	};
	// Slabs at another height than their floor's (landings): labelled with it in the picker, once for the pieces a well left of one
	for (int32 SlabIndex = 0; SlabIndex < Preview.Slabs.Num() && SlabIndex * 4 + 3 < PreviewSlabOverviewCorners.Num(); ++SlabIndex) {
		const TArray<int32>& Sources = Preview.SlabSourceIndices;
		const bool bLaterPiece = SlabIndex > 0 && Sources.IsValidIndex(SlabIndex) && Sources[SlabIndex] == Sources[SlabIndex - 1];
		if (!bLaterPiece && Preview.SlabAtOtherHeightFlags.IsValidIndex(SlabIndex) && Preview.SlabAtOtherHeightFlags[SlabIndex]) {
			const FWallBox& Slab = Preview.Slabs[SlabIndex];
			PreviewSlabLabels.Add({ OverviewCentre(PreviewSlabOverviewCorners, SlabIndex), SiteImport::FormatFloorHeight(Slab.BottomCentre.Z + Slab.Size.Z) });
		}
	}
	// Escalators whose top end is a guess, or reaches its floor only across a gap; stairs laid flat or not sure of
	for (int32 ObjectIndex = 0; ObjectIndex < Preview.Objects.Num() && ObjectIndex * 4 + 3 < PreviewObjectOverviewCorners.Num(); ++ObjectIndex) {
		const FDxfObject& Object = Preview.Objects[ObjectIndex];
		if (Object.bDirectionUnknown) {
			PreviewObjectLabels.Add({ OverviewCentre(PreviewObjectOverviewCorners, ObjectIndex), TEXT("direction?") });
		} else if (Object.SettledGapMetres > 0.0) {
			PreviewObjectLabels.Add({ OverviewCentre(PreviewObjectOverviewCorners, ObjectIndex), FString::Printf(TEXT("%.2f m off"), Object.SettledGapMetres) });
		}
	}
	UE_LOG(LogSiteImport, Verbose, TEXT("Preview: %s (%.0f ms)"), *PreviewMessage, (FPlatformTime::Seconds() - StartTime) * 1000.0);
}

bool USiteImportSubsystem::BuildFloor(int32 AreaIndex, const FShapeLevelMatches& ShapeLevelMatches, FSiteImportBuild& OutFloorBuild, FSiteImportFloor& OutFloor,
	FString& OutFloorMessage) const {
	const TArray<FImportArea>& Areas = GetAreas();
	const FImportArea* FloorArea = Areas.IsValidIndex(AreaIndex) ? &Areas[AreaIndex] : nullptr;
	const double FloorHeight = FloorArea ? FloorArea->FloorHeight : 0.0;
	const bool bRaised = FMath::Abs(FloorHeight) >= SiteImport::MinSlabFloorHeightMetres;
	OutFloor = FSiteImportFloor();
	OutFloor.Name = FloorArea ? FloorArea->Name : FString();
	OutFloor.AreaIndex = AreaIndex;
	OutFloor.FloorHeight = FloorHeight;
	OutFloorBuild.Slabs.Reset();
	OutFloorBuild.SlabAtOtherHeightFlags.Reset();
	// Each slab's top, from the floor's: its shape's level in a section, else the floor's
	TArray<double> SlabRises;
	// The floor as the import area of a copy of the settings: walls only from its box, about the same origin as the others
	if (bIsDrawing) {
		const FDxfSettings FloorSettings = MakeFloorDrawingSettings(AreaIndex);
		bool bNoWalls = false;
		const bool bHasWalls = BuildDrawingWalls(Drawing, FloorSettings, OutFloorMessage, OutFloorBuild, bNoWalls);
		if (!bHasWalls && !bNoWalls) {
			return false;
		}
		const FString NoWallsMessage = OutFloorMessage;
		if (!BuildDrawingObjects(AreaIndex, FloorSettings, OutFloorBuild, OutFloor, OutFloorMessage)) {
			return false;
		}
		// No wall lines, but barriers, boxes or pillars (a mezzanine, a platform edge marked on its own): a floor of those
		if (!bHasWalls && OutFloorBuild.Objects.IsEmpty()) {
			OutFloorMessage = NoWallsMessage;
			return false;
		}
		if (!bHasWalls) {
			OutFloorBuild.Summary = FloorSettings.KeepArea.bIsValid ? FString::Printf(TEXT("inside the %s (no walls)"), SiteImport::GetKeepAreaName(Areas))
				: FString(TEXT("(no walls)"));
		}
		if (!BuildDrawingSlabs(AreaIndex, FloorSettings, ShapeLevelMatches, OutFloorBuild, OutFloor, SlabRises, OutFloorMessage)) {
			return false;
		}
	} else {
		FFloorplanSettings FloorSettings = Settings;
		if (FloorArea) {
			FloorSettings.ImportArea = AreaIndex;
			FloorSettings.Sanitize();
		}
		if (!BuildPictureWalls(Floorplan, FloorSettings, GetPlanSizeMetres(), OutFloorMessage, OutFloorBuild)) {
			return false;
		}
	}
	TArray<FWallBox>& Slabs = OutFloorBuild.Slabs;
	OutFloor.bSlabsFromDrawing = !Slabs.IsEmpty();
	const bool bSlabAtFloorHeight = OutFloorBuild.SlabAtOtherHeightFlags.Contains(false);
	if (bRaised && !bSlabAtFloorHeight) {
		// No floor drawn at its height: one under its walls (under its objects, a floor of only those)
		TArray<FWallBox> Footprints = OutFloorBuild.Walls;
		if (Footprints.IsEmpty()) {
			for (const FDxfObject& Object : OutFloorBuild.Objects) {
				Footprints.Add(Object.Box);
			}
		}
		Slabs.Add(SiteImport::MakeSlabUnderWalls(Footprints));
		SlabRises.Add(0.0);
		OutFloorBuild.SlabAtOtherHeightFlags.Add(false);
		OutFloor.bSlabUnderWalls = true;
	}
	OutFloor.WallCount = OutFloorBuild.Walls.Num();
	OutFloor.SlabCount = Slabs.Num();
	// A slab's top at its height from the floor; then up to the floor, and along its shift
	for (int32 SlabIndex = 0; SlabIndex < Slabs.Num(); ++SlabIndex) {
		Slabs[SlabIndex].BottomCentre.Z += SlabRises[SlabIndex] - SiteImport::SlabThicknessMetres;
	}
	if (!FloorArea) {
		return true;
	}
	for (FWallBox& Wall : OutFloorBuild.Walls) {
		SiteImport::FloorToWorld(Wall, *FloorArea);
	}
	for (FWallBox& Slab : Slabs) {
		SiteImport::FloorToWorld(Slab, *FloorArea);
	}
	for (FDxfObject& Object : OutFloorBuild.Objects) {
		SiteImport::FloorToWorld(Object.Box, *FloorArea);
	}
	if (!FloorArea->Shift.IsZero()) {
		// Where the shift puts it, not where it's drawn
		OutFloorBuild.ReachMetres = GetReachMetres(OutFloorBuild.Walls);
		if (OutFloorBuild.ReachMetres > MaxPlanSizeMetres) {
			OutFloorMessage = FString::Printf(TEXT("its shift puts its walls %.1f km from the world centre (at most %.0f m): check the shift"),
				OutFloorBuild.ReachMetres / 1000.0, MaxPlanSizeMetres);
			return false;
		}
	}
	return true;
}

bool USiteImportSubsystem::BuildDrawingSlabs(int32 AreaIndex, const FDxfSettings& FloorSettings, const FShapeLevelMatches& ShapeLevelMatches,
	FSiteImportBuild& OutFloorBuild, FSiteImportFloor& OutFloor, TArray<double>& OutSlabRises, FString& OutFloorMessage) const {
	const TArray<FImportArea>& Areas = GetAreas();
	const bool bHasFloorArea = Areas.IsValidIndex(AreaIndex);
	const double FloorHeight = OutFloor.FloorHeight;
	// A shape never takes another floor's level: that's the other floor's outline meeting the same walls
	TArray<double> OtherFloorHeights;
	for (int32 Index = 0; Index < Areas.Num(); ++Index) {
		if (Index != AreaIndex && Areas[Index].Kind == EImportAreaKind::Top) {
			OtherFloorHeights.Add(Areas[Index].FloorHeight);
		}
	}
	auto GetShapeHeight = [&ShapeLevelMatches, &OtherFloorHeights, FloorHeight](int32 DrawingShapeIndex) {
		const TArray<FShapeLevelMatch>* Matches = ShapeLevelMatches.Find(DrawingShapeIndex);
		const FShapeLevelMatch* Level = Matches ? SiteImport::PickShapeLevel(*Matches, FloorHeight, OtherFloorHeights) : nullptr;
		return Level ? Level->Height : FloorHeight;
	};
	// Every floor's own shapes (SiteImport::FindShapeFloor), those at 0 m too: the level's own floor may carry no navmesh
	// (the empty station level's doesn't: a platform drawn at 0 m needs its Floor, as PunggolCoast's has)
	auto IsShapeWanted = [&](int32 DrawingShapeIndex) {
		return !bHasFloorArea || SiteImport::FindShapeFloor(Drawing.Shapes[DrawingShapeIndex], Areas) == AreaIndex;
	};
	bool bTooMany = false;
	TArray<int32> SlabShapeIndices;
	OutFloorBuild.Slabs = SiteImport::BuildSlabsFromDxf(Drawing, FloorSettings, SiteImport::MaxSlabsPerFloor, bTooMany, &SlabShapeIndices, IsShapeWanted);
	if (bTooMany) {
		OutFloorMessage = FString::Printf(TEXT("more than %d slabs from its Floors layers: give the Floors role only to layers with floors' outlines"),
			SiteImport::MaxSlabsPerFloor);
		return false;
	}
	for (int32 SlabIndex = 0; SlabIndex < OutFloorBuild.Slabs.Num(); ++SlabIndex) {
		const double Rise = GetShapeHeight(SlabShapeIndices[SlabIndex]) - FloorHeight;
		const bool bAtOtherHeight = FMath::Abs(Rise) >= SiteImport::SameHeightMetres;
		if (bAtOtherHeight) {
			++OutFloor.OtherHeightSlabCount;
			OutFloor.OtherSlabHeights.AddUnique(FloorHeight + Rise);
		}
		OutSlabRises.Add(Rise);
		OutFloorBuild.SlabAtOtherHeightFlags.Add(bAtOtherHeight);
	}
	OutFloor.OtherSlabHeights.Sort();
	return true;
}

bool USiteImportSubsystem::BuildDrawingObjects(int32 AreaIndex, const FDxfSettings& FloorSettings, FSiteImportBuild& OutFloorBuild,
	FSiteImportFloor& OutFloor, FString& OutFloorMessage) const {
	const TArray<FImportArea>& Areas = GetAreas();
	// A box or pillar on the first floor whose box holds it, as slabs are (overlapping areas don't both make it); no areas: the keep area
	TFunction<bool(const FVector2D&)> IsOnFloor;
	if (Areas.IsValidIndex(AreaIndex)) {
		IsOnFloor = [&Areas, AreaIndex](const FVector2D& Centre) { return SiteImport::FindFloorAt(Centre, Areas) == AreaIndex; };
	}
	// Objects thinner than a block can be are snapped to it at their first edit: don't make them
	FDxfObjectsResult ObjectBuild = SiteImport::BuildObjectsFromDxf(Drawing, FloorSettings,
		SiteImport::GetPillarHeight(Areas, AreaIndex, FloorSettings.TopFloorPillarHeight), SiteImport::MaxObjectsPerFloor,
		ULayoutEditorSystem::MinBlockSize, MoveTemp(IsOnFloor));
	if (ObjectBuild.bTooDense) {
		OutFloorMessage = TEXT("the Barriers layers' lines are too dense to compare: set the layers that aren't barriers (hatching) to Ignore");
		return false;
	}
	if (ObjectBuild.bTooMany) {
		OutFloorMessage = FString::Printf(TEXT("more than %d objects from its object layers (Barriers, Boxes, Pillars, Gantries, Escalators, Stairs): give those roles only to layers of such objects"),
			SiteImport::MaxObjectsPerFloor);
		return false;
	}
	OutFloorBuild.Objects = MoveTemp(ObjectBuild.Objects);
	OutFloorBuild.DirectionTextIndices = MoveTemp(ObjectBuild.DirectionTextIndices);
	OutFloor.ObjectCounts = CountObjectsByKind(OutFloorBuild.Objects);
	return true;
}

FDxfSettings USiteImportSubsystem::MakeFloorDrawingSettings(int32 AreaIndex) const {
	FDxfSettings FloorSettings = DrawingSettings;
	if (GetAreas().IsValidIndex(AreaIndex)) {
		FloorSettings.ImportArea = AreaIndex;
		FloorSettings.Sanitize();
	}
	return FloorSettings;
}

bool USiteImportSubsystem::BuildDrawingLabelPoints(FSiteImportBuild& Out, FString& OutMessage) const {
	const TArray<FImportArea>& Areas = GetAreas();
	for (FSiteImportFloor& Floor : Out.Floors) {
		const int32 AreaIndex = Floor.AreaIndex;
		// A label on the first floor whose box holds its text, as objects are; no areas: the keep area
		TFunction<bool(const FVector2D&)> IsOnFloor;
		if (Areas.IsValidIndex(AreaIndex)) {
			IsOnFloor = [&Areas, AreaIndex](const FVector2D& Position) { return SiteImport::FindFloorAt(Position, Areas) == AreaIndex; };
		}
		// The floor's own most, or what the most in all leaves
		const int32 LeftInAll = MaxLabelPoints - Out.LabelPoints.Num();
		const bool bAllFloorsLimit = LeftInAll < SiteImport::MaxLabelPointsPerFloor;
		FDxfLabelPointsResult FloorPoints = SiteImport::BuildLabelPointsFromDxf(Drawing, MakeFloorDrawingSettings(AreaIndex), MoveTemp(IsOnFloor),
			Out.DirectionTextIndices, bAllFloorsLimit ? LeftInAll : SiteImport::MaxLabelPointsPerFloor);
		if (FloorPoints.bTooMany) {
			OutMessage = bAllFloorsLimit
				? FString::Printf(TEXT("The floors would make more than %d spawners and waypoints in all: give the Labels role only to layers of labels"), MaxLabelPoints)
				: FString::Printf(TEXT("%s%sMore than %d spawners and waypoints from the Labels layers: give the Labels role only to layers of labels"),
					*Floor.Name, Out.Floors.Num() > 1 ? TEXT(": ") : TEXT(""), SiteImport::MaxLabelPointsPerFloor);
			return false;
		}
		const FVector FloorOffset = Areas.IsValidIndex(AreaIndex) ? SiteImport::GetFloorOffsetMetres(Areas[AreaIndex]) : FVector::ZeroVector;
		for (FDxfLabelPoint& Point : FloorPoints.Points) {
			Point.Location += FVector(FloorOffset.X, FloorOffset.Y, 0.0);
			Point.Location.Z = SiteImport::GetStandingHeight(Out.Slabs, Out.SlabAreaIndices, FVector2D(Point.Location), AreaIndex, Floor.FloorHeight);
			++(Point.bSpawner ? Floor.SpawnerCount : Floor.WaypointCount);
			Out.LabelPointAreaIndices.Add(AreaIndex);
		}
		Out.LabelTitlesLeftOut += FloorPoints.TitlesLeftOut;
		Out.LabelPoints.Append(MoveTemp(FloorPoints.Points));
	}
	Out.DuplicateLabelNames = SiteImport::FindDuplicateLabelNames(Out.LabelPoints);
	return true;
}

bool USiteImportSubsystem::BuildFloors(FString& OutMessage, FSiteImportBuild& Out) const {
	Out = FSiteImportBuild();
	const TArray<FImportArea>& Areas = GetAreas();
	// Every top area is a floor; no areas: the whole floorplan is one, at 0 m (areas with no top view: the build refuses)
	TArray<int32> FloorAreaIndices = SiteImport::GetFloorAreaIndices(Areas);
	if (FloorAreaIndices.IsEmpty()) {
		FloorAreaIndices.Add(INDEX_NONE);
	}
	const bool bManyFloors = FloorAreaIndices.Num() > 1;
	FSiteImportBuild FloorBuild;
	const FShapeLevelMatches ShapeLevelMatches = MatchShapesToLevels();	// the same for every floor
	for (const int32 AreaIndex : FloorAreaIndices) {
		FloorBuild = FSiteImportBuild();
		FSiteImportFloor FloorSummary;
		FString FloorMessage;
		if (!BuildFloor(AreaIndex, ShapeLevelMatches, FloorBuild, FloorSummary, FloorMessage)) {
			// One floor that can't be placed refuses them all, naming it
			OutMessage = bManyFloors ? FString::Printf(TEXT("%s: %s"), *Areas[AreaIndex].Name, *FloorMessage) : FloorMessage;
			return false;
		}
		Out.Floors.Add(FloorSummary);
		Out.SlabAtOtherHeightFlags.Append(FloorBuild.SlabAtOtherHeightFlags);
		auto AppendAreaIndices = [AreaIndex](TArray<int32>& AreaIndices, int32 Count) {
			for (int32 Added = 0; Added < Count; ++Added) {
				AreaIndices.Add(AreaIndex);
			}
		};
		AppendAreaIndices(Out.WallAreaIndices, FloorBuild.Walls.Num());
		AppendAreaIndices(Out.SlabAreaIndices, FloorBuild.Slabs.Num());
		AppendAreaIndices(Out.ObjectAreaIndices, FloorBuild.Objects.Num());
		Out.Walls.Append(MoveTemp(FloorBuild.Walls));
		Out.Slabs.Append(MoveTemp(FloorBuild.Slabs));
		Out.Objects.Append(MoveTemp(FloorBuild.Objects));
		Out.DirectionTextIndices.Append(MoveTemp(FloorBuild.DirectionTextIndices));
		Out.PlanSize = FVector2D::Max(Out.PlanSize, FloorBuild.PlanSize);
		Out.ReachMetres = FMath::Max(Out.ReachMetres, FloorBuild.ReachMetres);
		if (Out.Walls.Num() > MaxWalls) {
			OutMessage = FString::Printf(TEXT("The floors would make more than %d walls in all: %s"), MaxWalls, FloorBuild.FewerWallsHint);
			return false;
		}
		if (Out.Objects.Num() > MaxObjects) {
			OutMessage = FString::Printf(TEXT("The floors would make more than %d objects (barriers, boxes, pillars, gantries, escalators, stairs) in all: give those roles only to layers of such objects"),
				MaxObjects);
			return false;
		}
	}
	// Which end of each escalator is its top, by every floor's slabs (a platform's escalators meet the concourse's
	// landings); one drawn twice is made once, so the floors are counted again
	TArray<double> FloorHeights;
	for (const FSiteImportFloor& Floor : Out.Floors) {
		FloorHeights.Add(Floor.FloorHeight);
	}
	Out.EscalatorResolveCounts = SiteImport::ResolveEscalators(Out.Objects, Out.ObjectAreaIndices, Out.Slabs, FloorHeights,
		DrawingSettings.TopFloorEscalatorRise);
	// Each stair from the floor or landing at one end up to the one it arrives at (the platform's to its 3 m landing)
	Out.StairResolveCounts = SiteImport::ResolveStairs(Out.Objects, Out.ObjectAreaIndices, Out.Slabs);
	// Named before the wells are cut out of the slabs: the gaps' slab indices are into the uncut slabs
	Out.EscalatorGapFloorName = GetGapFloorName(Out, Areas);
	for (FSiteImportFloor& Floor : Out.Floors) {
		Floor.ObjectCounts = FSiteImportObjectCounts();
		for (int32 Index = 0; Index < Out.Objects.Num(); ++Index) {
			if (Out.ObjectAreaIndices.IsValidIndex(Index) && Out.ObjectAreaIndices[Index] == Floor.AreaIndex) {
				Floor.ObjectCounts.Add(GetObjectKind(Out.Objects[Index]));
			}
		}
	}
	if (!CutEscalatorWellsInBuild(Out, OutMessage)) {
		return false;
	}
	// Spawners and waypoints last: they stand on the slabs (not in a well), and the escalators' UP / DN texts aren't labels
	if (bIsDrawing && !BuildDrawingLabelPoints(Out, OutMessage)) {
		return false;
	}
	// Every floor gives the same hints (the source's own settings)
	Out.FewerWallsHint = FloorBuild.FewerWallsHint;
	Out.ScaleSetting = FloorBuild.ScaleSetting;
	if (bManyFloors) {
		TArray<FString> FloorLines;
		for (const FSiteImportFloor& Floor : Out.Floors) {
			FloorLines.Add(DescribeFloor(Floor));
		}
		Out.Summary = FString::Printf(TEXT("on %d floors (%s)"), Out.Floors.Num(), *FString::Join(FloorLines, TEXT("; ")));
	} else {
		Out.Summary = FloorBuild.Summary;
		const FSiteImportFloor& Floor = Out.Floors[0];
		if (!Out.Slabs.IsEmpty() || !FMath::IsNearlyZero(Floor.FloorHeight)) {
			Out.Summary += FString::Printf(TEXT(", at %s"), *SiteImport::FormatFloorHeight(Floor.FloorHeight));
		}
		if (Floor.OtherHeightSlabCount > 0) {
			Out.Summary += FString::Printf(TEXT(" (%s at %s)"), *CountOf(Floor.OtherHeightSlabCount, TEXT("slab"), TEXT("slabs")), *JoinHeights(Floor.OtherSlabHeights));
		}
	}
	return true;
}

FFloorUnderlaysKey USiteImportSubsystem::GetFloorUnderlaysKey() const {
	FFloorUnderlaysKey Key;
	const TArray<int32> FloorAreaIndices = SiteImport::GetFloorAreaIndices(GetAreas());
	if (FloorAreaIndices.Num() < 2) {
		return Key;
	}
	// The area indices too: removing an area before a floor changes which area each picture shows
	for (const int32 AreaIndex : FloorAreaIndices) {
		Key.AreaIndices.Add(AreaIndex);
		Key.AreaBoxes.Add(GetAreas()[AreaIndex].Box);
	}
	Key.MainAreaIndex = GetImportArea();
	Key.MetresPerPixel = bIsDrawing ? 0.0 : Settings.MetresPerPixel;
	return Key;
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
	// The main floor lies at its shift
	return WorldToSourceUnshifted(World - GetFloorOffsetCm(GetImportArea()));
}

FVector2D USiteImportSubsystem::WorldToSourceUnshifted(const FVector& World) const {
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
	const FVector Offset = GetFloorOffsetCm(GetImportArea());
	return FVector(Metres.X * 100.0 + Offset.X, Metres.Y * 100.0 + Offset.Y, GetMainPictureZ());
}

void USiteImportSubsystem::RasterizeDrawing() {
	Floorplan = SiteImport::RasterizeDxf(Drawing, DrawingSettings, AFloorplanUnderlay::MaxTextureSize, DrawingMetresPerPixel);
	DrawingPlanSize = SiteImport::GetDxfPlanSizeMetres(Drawing, DrawingSettings);
	DrawingReach = SiteImport::GetDxfReachMetres(Drawing, DrawingSettings);
	bDrawingOriginInsideWallLayers = SiteImport::IsDrawingOriginInsideWallLayers(Drawing, DrawingSettings);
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
	RebuildOverview();
	MarkPreviewDirty();
	++FloorplanRevision;
	ResetAlignmentGeometryCaches();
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
		RebuildFloorUnderlays();	// removes them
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
	RebuildFloorUnderlays();
	UpdateUnderlay();
}

void USiteImportSubsystem::RebuildFloorUnderlays() {
	for (AFloorplanUnderlay* Old : FloorUnderlays) {
		if (IsValid(Old)) {
			Old->Destroy();
		}
	}
	FloorUnderlays.Reset();
	FloorUnderlayAreaIndices.Reset();
	FloorUnderlayCentresCm.Reset();
	FloorUnderlaysKey = GetFloorUnderlaysKey();
	UWorld* World = GetWorld();
	if (!HasFloorplan() || !World || FloorUnderlaysKey.AreaIndices.IsEmpty()) {
		return;
	}
	for (const int32 AreaIndex : FloorUnderlaysKey.AreaIndices) {
		if (AreaIndex == GetImportArea()) {
			continue;	// the main picture
		}
		// The floor's own part, its centre from the world origin (before its shift), its size
		FGrayImage Picture;
		FVector2D CentreMetres = FVector2D::ZeroVector;
		FVector2D SizeMetres = FVector2D::ZeroVector;
		if (bIsDrawing) {
			FDxfSettings FloorSettings = DrawingSettings;
			FloorSettings.ImportArea = AreaIndex;
			FloorSettings.Sanitize();
			double MetresPerPixel = 0.0;
			Picture = SiteImport::RasterizeDxfArea(Drawing, FloorSettings, AFloorplanUnderlay::MaxTextureSize, MetresPerPixel, CentreMetres);
			SizeMetres = SiteImport::GetPlanSizeMetres(Picture, MetresPerPixel);
		} else {
			const FBox2D& Box = GetAreas()[AreaIndex].Box;
			Picture = SiteImport::CropGrayImage(Floorplan, Box);
			SizeMetres = SiteImport::GetPlanSizeMetres(Picture, Settings.MetresPerPixel);
			const FVector Centre = SourceToWorld(Box.GetCenter()) - GetFloorOffsetCm(GetImportArea());
			CentreMetres = FVector2D(Centre.X, Centre.Y) / 100.0;
		}
		if (Picture.IsEmpty()) {
			continue;
		}
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AFloorplanUnderlay* FloorUnderlay = World->SpawnActor<AFloorplanUnderlay>(SpawnParams);
		if (!FloorUnderlay) {
			continue;
		}
		FloorUnderlay->SetPicture(Picture);
		FloorUnderlay->SetPlanSize(SizeMetres);
		FloorUnderlays.Add(FloorUnderlay);
		FloorUnderlayAreaIndices.Add(AreaIndex);
		FloorUnderlayCentresCm.Add(CentreMetres * 100.0);
	}
}

TArray<AFloorplanUnderlay*> USiteImportSubsystem::GetFloorUnderlays() const {
	TArray<AFloorplanUnderlay*> Out;
	for (AFloorplanUnderlay* Each : FloorUnderlays) {
		if (IsValid(Each)) {
			Out.Add(Each);
		}
	}
	return Out;
}

void USiteImportSubsystem::UpdateUnderlay() {
	if (!IsValid(Underlay)) {
		return;
	}
	// The floors' parts are drawn again when their areas (or a picture's scale) change; moved when their floors do
	if (!(GetFloorUnderlaysKey() == FloorUnderlaysKey)) {
		RebuildFloorUnderlays();
	}
	auto Apply = [this](AFloorplanUnderlay& Shown, const FVector& Location) {
		if (!Shown.GetActorLocation().Equals(Location)) {
			Shown.SetActorLocation(Location);
		}
		if (Shown.GetOpacity() != PictureOpacity) {
			Shown.SetOpacity(PictureOpacity);
		}
		if (Shown.IsHidden() == bShowPicture) {
			Shown.SetActorHiddenInGame(!bShowPicture);
		}
	};
	Underlay->SetPlanSize(GetPlanSizeMetres());
	Apply(*Underlay, GetFloorOffsetCm(GetImportArea()));
	for (int32 Index = 0; Index < FloorUnderlays.Num(); ++Index) {
		if (IsValid(FloorUnderlays[Index])) {
			Apply(*FloorUnderlays[Index], FVector(FloorUnderlayCentresCm[Index], 0.0) + GetFloorOffsetCm(FloorUnderlayAreaIndices[Index]));
		}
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
	const FVector WallDefaultSize = Layout->GetDefaultSize(WallType);
	if (WallDefaultSize.GetMin() <= 0.0) {
		OutMessage = TEXT("The layout has no Wall type to place");
		return false;
	}

	// Checked before anything is built or removed: a wrong scale or wrong units shouldn't cost the walls already there.
	// The preview is the same build: placed as it is when it's up to date
	const double StartTime = FPlatformTime::Seconds();
	FSiteImportBuild Built;
	if (!bPreviewDirty && bPreviewOk) {
		Built = Preview;
	} else if (!BuildFloors(OutMessage, Built)) {
		return false;
	}

	const FPlacedCounts Placed = PlaceGenerated(Built, WallType, WallDefaultSize);
	OutMessage = FString::Printf(TEXT("Placed %s %s"), *DescribeCounts(Placed.Walls, Placed.Objects, Placed.Slabs, Placed.Spawners, Placed.Waypoints),
		*Built.Summary);
	AppendPlacementNotes(OutMessage, Built, Placed.Walls, Placed.Removed);
	const FString SettlingNotes = DescribeSettlingNotes(Built);
	if (!SettlingNotes.IsEmpty()) {
		OutMessage += FString::Printf(TEXT(". %s"), *SettlingNotes);
	}
	if (Placed.Slabs < Built.Slabs.Num()) {
		OutMessage += Layout->FindObjectType(TEXT("Floor")) == INDEX_NONE ? FString(TEXT(". The layout has no Floor type: no slabs placed"))
			: FString::Printf(TEXT(". %s couldn't be placed"), *CountOf(Built.Slabs.Num() - Placed.Slabs, TEXT("slab"), TEXT("slabs")));
	}
	if (Placed.Objects.GetTotal() < Built.Objects.Num()) {
		OutMessage += FString::Printf(TEXT(". %s couldn't be placed (the layout needs their types: Barrier, Box, Pillar, Gantry, Escalator)"),
			*CountOf(Built.Objects.Num() - Placed.Objects.GetTotal(), TEXT("object"), TEXT("objects")));
	}
	if (Placed.Spawners + Placed.Waypoints < Built.LabelPoints.Num()) {
		OutMessage += FString::Printf(TEXT(". %s couldn't be placed"),
			*CountOf(Built.LabelPoints.Num() - Placed.Spawners - Placed.Waypoints, TEXT("spawner or waypoint"), TEXT("spawners and waypoints")));
	}
	const FString LabelPointNotes = DescribeLabelPointNotes(Built);
	if (!LabelPointNotes.IsEmpty()) {
		OutMessage += FString::Printf(TEXT(". %s"), *LabelPointNotes);
	}
	if (!Placed.Renamed.IsEmpty()) {
		OutMessage += FString::Printf(TEXT(". Names already taken: %s"), *JoinWithAnd(Placed.Renamed));
	}
	if (Placed.SettingsLost > 0) {
		OutMessage += FString::Printf(TEXT(". %s had no label of %s name this time: %s steps or sets are gone (Ctrl+Z brings them back)"),
			*CountOf(Placed.SettingsLost, TEXT("generated spawner or waypoint"), TEXT("generated spawners and waypoints")),
			Placed.SettingsLost == 1 ? TEXT("its") : TEXT("their"), Placed.SettingsLost == 1 ? TEXT("its") : TEXT("their"));
	}
	if (Placed.KeptSettings > 0) {
		OutMessage += FString::Printf(TEXT(". %s kept the steps and settings of the generated one of that name"),
			*CountOf(Placed.KeptSettings, TEXT("spawner or waypoint"), TEXT("spawners and waypoints")));
	}
	if (Placed.SpawnersWithoutSteps > 0) {
		OutMessage += FString::Printf(TEXT(". %s no steps yet and spawn nothing: select %s and add steps in the Spawner panel"),
			*CountOf(Placed.SpawnersWithoutSteps, TEXT("spawner has"), TEXT("spawners have")), Placed.SpawnersWithoutSteps == 1 ? TEXT("it") : TEXT("each"));
	}
	UE_LOG(LogSiteImport, Log, TEXT("%s (%.0f ms)"), *OutMessage, (FPlatformTime::Seconds() - StartTime) * 1000.0);
	return Placed.Walls + Placed.Objects.GetTotal() + Placed.Spawners + Placed.Waypoints > 0;
}

struct USiteImportSubsystem::FKeptLabelPointStates {
	TMap<FString, FLayoutObjectState> SpawnerStates;	// FString keys ignore case, as waypoint names are found
	TMap<FString, FLayoutObjectState> WaypointStates;
};

USiteImportSubsystem::FPlacedCounts USiteImportSubsystem::PlaceGenerated(const FSiteImportBuild& Built, int32 WallType, const FVector& WallDefaultSize) {
	ULayoutEditorSystem* Layout = GetLayout();
	ULayoutUndoRedoSystem* UndoRedo = GetUndoRedo();
	check(Layout && UndoRedo);

	// What users gave the generated spawners and waypoints (steps, sets, ...), by kind and name: the new ones of those
	// names get it back
	FKeptLabelPointStates Kept = GetGeneratedLabelPointStates();

	// Removing the old walls, slabs, objects, spawners and waypoints and placing the new ones is one Ctrl+Z
	UndoRedo->BeginStepGroup();
	FPlacedCounts Counts;
	Counts.Removed = ClearGenerated();
	TArray<AActor*> Placed;
	Placed.Reserve(Built.Walls.Num() + Built.Slabs.Num() + Built.Objects.Num() + Built.LabelPoints.Num());
	auto Place = [&](int32 Type, const FWallBox& Box, const FVector& TypeSize) {
		// SpawnObject stands the object on the location: a box's bottom
		AActor* Actor = Layout->SpawnObject(Type, Box.BottomCentre * 100.0, float(Box.Yaw), Box.Size / TypeSize);
		if (Actor) {
			// Before RecordPlaced, so redo makes them generated again; on an upper floor it also stops it clearing the navmesh below
			FLayoutObjectState::SetFromFloorplan(*Actor, true);
			Placed.Add(Actor);
		}
		return Actor != nullptr;
	};
	// A type by name, if the layout has it with a size (a mesh type): its index and default size (metres)
	auto FindSizedType = [&Layout](const TCHAR* TypeName, int32& OutType, FVector& OutTypeSize) {
		OutType = Layout->FindObjectType(TypeName);
		OutTypeSize = OutType != INDEX_NONE ? Layout->GetDefaultSize(OutType) : FVector::ZeroVector;
		return OutTypeSize.GetMin() > 0.0;
	};
	auto PlaceAs = [&](const TCHAR* TypeName, const FWallBox& Box) {
		int32 Type = INDEX_NONE;
		FVector TypeSize;
		return FindSizedType(TypeName, Type, TypeSize) && Place(Type, Box, TypeSize);
	};
	for (const FWallBox& Wall : Built.Walls) {
		Counts.Walls += Place(WallType, Wall, WallDefaultSize) ? 1 : 0;
	}
	for (const FWallBox& Slab : Built.Slabs) {
		Counts.Slabs += PlaceAs(TEXT("Floor"), Slab) ? 1 : 0;
	}
	// A gantry or an escalator: its actor at its own size (its scale, metres), an escalator running down already when it
	// begins play (its lanes are built once, and RecordPlaced's photo has it)
	auto PlaceActor = [&](int32 Type, const FDxfObject& Object) {
		const TArray<FLayoutObjectType>& Types = Layout->GetObjectTypes();
		if (!Types.IsValidIndex(Type) || !Types[Type].ActorClass) {
			return false;
		}
		// A gantry keeps its class's height (Z 0); an escalator stands at its foot, its run, width and rise
		FVector Location = Object.Box.BottomCentre;
		FVector Scale(Object.Box.Size.X, Object.Box.Size.Y, 0.0);
		if (Object.Role == EDxfLayerRole::Escalators) {
			const FEscalatorPlacement Placement = SiteImport::GetEscalatorPlacement(Object.Box);
			Location = Placement.FootMetres;
			Scale = FVector(Placement.RunMetres, Object.Box.Size.Y, Object.Box.Size.Z);
		}
		const bool bRunsDown = Object.bRunsDown;
		AActor* Actor = Layout->SpawnObjectScaled(Type, Location * 100.0, float(Object.Box.Yaw), Scale, [bRunsDown](AActor& New) {
			if (ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(&New)) {
				Escalator->SetRunsDown(bRunsDown);
			}
			FLayoutObjectState::SetFromFloorplan(New, true);
		});
		if (Actor) {
			Placed.Add(Actor);
		}
		return Actor != nullptr;
	};
	// A stair: a Box tipped up its run, its top face from its foot to the floor or landing it arrives at, as the team's
	// stairs are. Spawned at once where it goes (the Box mesh's pivot is its middle), flagged before BeginPlay as loading
	// does: SetFromFloorplan judges the navmesh under it by its height
	auto PlaceStair = [&](const FDxfObject& Object) {
		int32 Type = INDEX_NONE;
		FVector TypeSize;
		if (!FindSizedType(GetObjectTypeName(ESiteImportObjectKind::Stair), Type, TypeSize)) {
			return false;
		}
		const FStairPlacement Stair = SiteImport::GetStairPlacement(Object.Box);
		const FTransform Transform(FRotator(Stair.PitchDegrees, Object.Box.Yaw, 0.0), Stair.CentreMetres * 100.0,
			Layout->GetObjectTypes()[Type].Scale * (Stair.SizeMetres / TypeSize));
		AActor* Actor = Layout->SpawnObjectAt(Type, Transform, [](AActor& New) { FLayoutObjectState::SetFromFloorplan(New, true); });
		if (Actor) {
			Placed.Add(Actor);
		}
		return Actor != nullptr;
	};
	for (const FDxfObject& Object : Built.Objects) {
		const ESiteImportObjectKind Kind = GetObjectKind(Object);
		if (Kind == ESiteImportObjectKind::Stair ? PlaceStair(Object)
			: Object.HasDirection() ? PlaceActor(Layout->FindObjectType(GetObjectTypeName(Kind)), Object) : PlaceAs(GetObjectTypeName(Kind), Object.Box)) {
			Counts.Objects.Add(Kind);
		}
	}
	PlaceLabelPoints(Built, Kept, Placed, Counts);
	// Kept states no label point took: what users gave those is gone
	auto CountLost = [](const TMap<FString, FLayoutObjectState>& States) {
		int32 Lost = 0;
		for (const TPair<FString, FLayoutObjectState>& State : States) {
			Lost += State.Value.Steps.IsEmpty() && State.Value.WaypointSets.IsEmpty() ? 0 : 1;
		}
		return Lost;
	};
	Counts.SettingsLost = CountLost(Kept.SpawnerStates) + CountLost(Kept.WaypointStates);
	UndoRedo->RecordPlaced(Placed);
	UndoRedo->EndStepGroup();
	return Counts;
}

USiteImportSubsystem::FKeptLabelPointStates USiteImportSubsystem::GetGeneratedLabelPointStates() const {
	FKeptLabelPointStates Kept;
	for (AActor* Actor : GetGeneratedActors()) {
		const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actor);
		if (Waypoint && !Waypoint->GetWaypointName().IsEmpty()) {
			FLayoutObjectState State;
			State.Refresh(*Actor);
			(Actor->IsA<ASpawnerWaypoint>() ? Kept.SpawnerStates : Kept.WaypointStates).Add(Waypoint->GetWaypointName(), MoveTemp(State));
		}
	}
	return Kept;
}

void USiteImportSubsystem::PlaceLabelPoints(const FSiteImportBuild& Built, FKeptLabelPointStates& Kept, TArray<AActor*>& Placed, FPlacedCounts& Counts) {
	ULayoutEditorSystem* Layout = GetLayout();
	check(Layout);
	for (const FDxfLabelPoint& Point : Built.LabelPoints) {
		FLayoutObjectState KeptState;
		const bool bKept = !Point.Name.IsEmpty() && (Point.bSpawner ? Kept.SpawnerStates : Kept.WaypointStates).RemoveAndCopyValue(Point.Name, KeptState);
		const int32 Type = Point.bSpawner ? Layout->GetSpawnerType() : Layout->GetWaypointType();
		AActor* Actor = Layout->SpawnObject(Type, Point.Location * 100.0, float(Point.Yaw), FVector::OneVector, [&Point, &KeptState, bKept](AActor& New) {
			if (bKept) {
				KeptState.ApplyBeforeBeginPlay(New);	// its steps, personality, batch, delay, sets, arrival area
			}
			if (ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&New)) {
				Waypoint->WaypointName = Point.Name;
			}
			ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&New);
			if (Spawner && Point.HasSpawnArea()) {
				Spawner->spawnLength = float(Point.SpawnArea.X);
				Spawner->spawnWidth = float(Point.SpawnArea.Y);
			}
			FLayoutObjectState::SetFromFloorplan(New, true);
		});
		const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actor);
		if (!Waypoint) {
			continue;
		}
		Placed.Add(Actor);
		++(Point.bSpawner ? Counts.Spawners : Counts.Waypoints);
		Counts.KeptSettings += bKept ? 1 : 0;
		if (!Point.Name.IsEmpty() && !Waypoint->GetWaypointName().Equals(Point.Name)) {
			Counts.Renamed.Add(FString::Printf(TEXT("%s (now %s)"), *Point.Name, *Waypoint->GetWaypointName()));
		}
		if (const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Actor)) {
			Counts.SpawnersWithoutSteps += HasWalkStep(*Spawner) ? 0 : 1;
		}
	}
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
	if (const ULayoutEditorSystem* Layout = GetLayout()) {
		for (const FLayoutObject& Object : Layout->GetObjects()) {
			if (IsValid(Object.Actor) && FLayoutObjectState::IsFromFloorplan(*Object.Actor)) {
				Actors.Add(Object.Actor);
			}
		}
	}
	return Actors;
}

int32 USiteImportSubsystem::GetGeneratedCount() const {
	int32 Count = 0;
	if (const ULayoutEditorSystem* Layout = GetLayout()) {
		for (const FLayoutObject& Object : Layout->GetObjects()) {
			Count += IsValid(Object.Actor) && FLayoutObjectState::IsFromFloorplan(*Object.Actor) ? 1 : 0;
		}
	}
	return Count;
}

TArray<ASpawnerWaypoint*> USiteImportSubsystem::GetGeneratedSpawners() const {
	TArray<ASpawnerWaypoint*> Spawners;
	if (const ULayoutEditorSystem* Layout = GetLayout()) {
		for (const FLayoutObject& Object : Layout->GetObjects()) {
			ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Object.Actor);
			if (IsValid(Spawner) && FLayoutObjectState::IsFromFloorplan(*Spawner)) {
				Spawners.Add(Spawner);
			}
		}
	}
	return Spawners;
}

bool USiteImportSubsystem::HasWalkStep(const ASpawnerWaypoint& Spawner) {
	return Spawner.controllers.ContainsByPredicate([](const FControllerEntry& Step) {
		return Step.IsStep<FControllerFloorFragment>() && Step.HasTarget();
	});
}
