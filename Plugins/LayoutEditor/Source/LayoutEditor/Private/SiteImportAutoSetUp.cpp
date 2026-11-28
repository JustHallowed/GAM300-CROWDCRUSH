// USiteImportSubsystem's set-up by itself (the Import Floorplan panel's Simple view): a drawing's areas, floor shifts
// (LineUpFloors), levels, heights, main floor and origin filled in from what it holds, and what the settings are, in
// plain words. Kept out of SiteImportSubsystem.cpp, which is long enough. Uses only the subsystem's own setters, so every
// rule they keep (EditAreas' origin, sanitising, the preview's key, saving) holds as when the user sets the same by hand.

#include "SiteImportSubsystem.h"

namespace {
	/** "0 m", "6 m", "2.5 m": a height as the Simple view says it (to the centimetre, no trailing zeros) */
	FString MetresText(double Metres) {
		return FString::Printf(TEXT("%s m"), *FString::SanitizeFloat(FMath::RoundToDouble(Metres * 100.0) / 100.0, 0));
	}

	/** Floors (area indices) from lowest to highest, a tie in area order */
	TArray<int32> GetFloorsByHeight(const TArray<FImportArea>& Areas) {
		TArray<int32> Floors = SiteImport::GetFloorAreaIndices(Areas);
		Floors.StableSort([&Areas](int32 A, int32 B) { return Areas[A].FloorHeight < Areas[B].FloorHeight; });
		return Floors;
	}

	/**
	 * The floor a station is placed by: the lowest; of equal ones, one whose height is from a level (a floor no level was
	 * found for is at 0 m only for want of one), then the largest plan. INDEX_NONE without floors
	 */
	int32 ChooseMainFloor(const TArray<FImportArea>& Areas) {
		int32 MainFloorIndex = INDEX_NONE;
		for (const int32 Index : SiteImport::GetFloorAreaIndices(Areas)) {
			if (MainFloorIndex == INDEX_NONE) {
				MainFloorIndex = Index;
				continue;
			}
			const FImportArea& Floor = Areas[Index];
			const FImportArea& Main = Areas[MainFloorIndex];
			const double MetresBelowMain = Main.FloorHeight - Floor.FloorHeight;
			const bool bSameHeight = FMath::Abs(MetresBelowMain) < SiteImport::SameHeightMetres;
			const bool bBetterTie = Floor.IsHeightFromLevel() != Main.IsHeightFromLevel() ? Floor.IsHeightFromLevel()
				: Floor.Box.GetArea() > Main.Box.GetArea();
			if (MetresBelowMain >= SiteImport::SameHeightMetres || (bSameHeight && bBetterTie)) {
				MainFloorIndex = Index;
			}
		}
		return MainFloorIndex;
	}

	/** The side views (indices) with section levels */
	TArray<int32> GetSideAreasWithLevels(const TArray<FImportArea>& Areas) {
		TArray<int32> Sides;
		for (int32 Index = 0; Index < Areas.Num(); ++Index) {
			if (Areas[Index].Kind == EImportAreaKind::Side && !Areas[Index].SectionLevels.IsEmpty()) {
				Sides.Add(Index);
			}
		}
		return Sides;
	}

	/** "4 grid labels", "one escalator drawn on both plans": what lined a floor up, as the panel says it */
	FString DescribeLineUpEvidence(bool bByGridLabels, int32 NumAgreeingGroups) {
		if (NumAgreeingGroups == 1) {
			return bByGridLabels ? TEXT("one grid label") : TEXT("one escalator drawn on both plans");
		}
		return FString::Printf(TEXT("%d %s"), NumAgreeingGroups, bByGridLabels ? TEXT("grid labels") : TEXT("escalators drawn on both plans"));
	}

	/** The area whose box is Box (areas are found again by their boxes: removing one renumbers the others); INDEX_NONE if none */
	int32 FindAreaByBox(const TArray<FImportArea>& Areas, const FBox2D& Box) {
		return Areas.IndexOfByPredicate([&Box](const FImportArea& Area) { return SiteImport::IsSameBox(Area.Box, Box); });
	}

	/** A side view's level heights, lowest first (drawing Y) */
	TArray<double> GetSortedLevelYs(const FImportArea& SideArea) {
		TArray<double> Ys;
		for (const FSectionLevel& Level : SideArea.SectionLevels) {
			Ys.Add(Level.Y);
		}
		Ys.Sort();
		return Ys;
	}
}

bool USiteImportSubsystem::AutoSetUp() {
	if (!bIsDrawing || Drawing.IsEmpty()) {
		return false;
	}
	// A drawing drawn in metres whose header says mm: every view would be one, every size a thousandth
	if (ShouldSuggestMetres()) {
		FDxfSettings MetresSettings = DrawingSettings;
		MetresSettings.Units = SiteImport::DxfUnitsMetres;
		SetDrawingSettings(MetresSettings);
	}

	// Afresh: the drawing centred on its walls as when it was opened, then the views it holds, largest first (the
	// first plan is the main floor until the heights say which is lowest)
	SetUseDrawingOrigin(false);
	ClearAreas();
	for (const FDxfViewGuess& View : SuggestAreas()) {
		AddArea(View.Box.Min, View.Box.Max, View.Kind, View.Title);
	}
	// Plans drawn beside each other put over each other, before the levels: the sections are fitted to the floors' shapes
	// where they are
	LineUpFloors();

	// Each side view's floor levels, all at once (its lowest level is its datum at 0 m until the main floor is
	// chosen), then every floor its level
	SingleLineLevelGuesses.Reset();
	AutoSetUpRevision = FloorplanRevision;
	const double MetresPerUnit = GetDrawingMetresPerUnit();
	for (int32 Index = 0; Index < GetAreas().Num(); ++Index) {
		if (GetAreas()[Index].Kind != EImportAreaKind::Side) {
			continue;
		}
		const FSectionFloorLevels FloorLevels = SiteImport::FindSectionFloorLevels(Drawing, DrawingSettings, Index, GetSectionLines(Index));
		if (FloorLevels.Ys.IsEmpty()) {
			continue;
		}
		FImportArea SideArea = GetAreas()[Index];
		for (const double Y : FloorLevels.Ys) {
			SiteImport::AddSectionLevel(SideArea, Y, MetresPerUnit);
		}
		if (SetArea(Index, SideArea) && !FloorLevels.bFromSlabs) {
			SingleLineLevelGuesses.Add({ SideArea.Box, GetSortedLevelYs(SideArea) });
		}
	}
	// Linked one at a time in area order, a floor whose largest shape meets two free levels waits: once the other floor
	// takes one, the next pass gives it the other. Each pass links at least one floor or stops
	for (int32 Pass = 0; Pass < SiteImport::MaxImportAreas; ++Pass) {
		if (LinkFloorsToShapeLevels().IsEmpty()) {
			break;
		}
	}

	// The lowest floor stands on the world's floor: its level is the datum, at 0 m (the others keep how far above it
	// they're drawn), and it's the main floor. Other sections are put on the same zero
	const int32 MainFloorIndex = ChooseMainFloor(GetAreas());
	if (MainFloorIndex != INDEX_NONE) {
		// The floors were lined up onto the first plan: moved so the lowest, now the main one, has no shift
		RebaseFloorShifts(MainFloorIndex);
		const FImportArea MainFloor = GetAreas()[MainFloorIndex];
		if (MainFloor.IsHeightFromLevel()) {
			SetSectionDatum(MainFloor.HeightFrom.SideAreaIndex, MainFloor.HeightFrom.LevelIndex, 0.0);
			AlignSectionDatums(MainFloor.HeightFrom.SideAreaIndex);
		}
		SetImportArea(MainFloorIndex);
	}

	// A drawing exported from a layout has the layout's (0, 0) on its main floor: keep it, so the station lands where
	// that layout's does. Otherwise the main floor's walls go in the middle of the world
	const bool bOriginOnMainFloor = GetAreas().IsValidIndex(MainFloorIndex) && GetAreas()[MainFloorIndex].Box.IsInsideOrOn(FVector2D::ZeroVector);
	if (bOriginOnMainFloor) {
		SetUseDrawingOrigin(true);
	} else {
		CentreDrawingOnWallLayers();
	}
	return true;
}

int32 USiteImportSubsystem::LineUpFloors(FString* OutMessage) {
	AutoFloorShifts.Reset();
	AutoFloorShiftsRevision = FloorplanRevision;
	const TArray<int32> FloorAreaIndices = SiteImport::GetFloorAreaIndices(GetAreas());
	if (!bIsDrawing || FloorAreaIndices.Num() < 2) {
		if (OutMessage) {
			*OutMessage = TEXT("Lining up needs a drawing with two plans (Top views) or more");
		}
		return 0;
	}
	const double MetresPerUnit = GetDrawingMetresPerUnit();
	const FVector2D MetresPerSourceUnit = GetPlanMetresPerSourceUnit();
	// Each plan's labels, and its escalators only once labels have lined up all they can (building them builds all its objects)
	TMap<int32, TArray<FGridLabel>> GridLabelsByFloor;
	TMap<int32, TArray<FWallBox>> EscalatorOutlinesByFloor;
	for (const int32 FloorIndex : FloorAreaIndices) {
		GridLabelsByFloor.Add(FloorIndex, SiteImport::FindGridLabels(Drawing, GetAreas()[FloorIndex].Box, MetresPerUnit));
	}
	auto GetCachedEscalatorOutlines = [this, &EscalatorOutlinesByFloor](int32 FloorIndex) -> const TArray<FWallBox>& {
		if (const TArray<FWallBox>* Cached = EscalatorOutlinesByFloor.Find(FloorIndex)) {
			return *Cached;
		}
		return EscalatorOutlinesByFloor.Add(FloorIndex, GetEscalatorOutlines(FloorIndex));
	};

	// From the import area, onto any floor lined up, so plans sharing no label with it chain through another. Grid labels
	// line up all they can before escalators line up any: a weak escalator match mustn't take a floor its labels would place
	const int32 StartFloorIndex = FloorAreaIndices.Contains(GetImportArea()) ? GetImportArea() : FloorAreaIndices[0];
	TArray<int32> LinedUpFloorIndices = { StartFloorIndex };
	TArray<int32> WaitingFloorIndices = FloorAreaIndices.FilterByPredicate([StartFloorIndex](int32 Index) { return Index != StartFloorIndex; });
	TArray<FString> LinedUpDescriptions;
	// One pass of a method over the waiting floors; an escalator pass stops at its first floor, so labels get another try
	// first at the floors it may have opened up
	auto LineUpOnePass = [&](EFloorLineUpMethod Method) {
		bool bProgress = false;
		for (int32 WaitingIndex = 0; WaitingIndex < WaitingFloorIndices.Num(); ++WaitingIndex) {
			const int32 FloorIndex = WaitingFloorIndices[WaitingIndex];
			bool bLinedUp = false;
			for (int32 LinedUpIndex = 0; LinedUpIndex < LinedUpFloorIndices.Num() && !bLinedUp; ++LinedUpIndex) {
				const int32 ReferenceIndex = LinedUpFloorIndices[LinedUpIndex];
				const FFloorShiftResult ShiftFound = Method == EFloorLineUpMethod::GridLabels
					? SiteImport::FindShiftFromGridLabels(GridLabelsByFloor[FloorIndex], GridLabelsByFloor[ReferenceIndex], MetresPerSourceUnit)
					: SiteImport::FindShiftFromOutlineCopies(GetCachedEscalatorOutlines(FloorIndex), GetCachedEscalatorOutlines(ReferenceIndex));
				const FImportArea& Reference = GetAreas()[ReferenceIndex];
				const FVector2D Shift = Reference.Shift + ShiftFound.OffsetMetres;
				if (!ShiftFound.IsFound() || Shift.GetAbsMax() > SiteImport::MaxFloorShiftMetres
					|| !SiteImport::DoShiftedPlansOverlap(GetAreas()[FloorIndex].Box, Shift, Reference.Box, Reference.Shift, MetresPerSourceUnit)
					|| !SetFloorShift(FloorIndex, Shift)) {
					continue;
				}
				// SetFloorShift replaces the areas (Reference no longer points at one): read them again
				const FImportArea& Floor = GetAreas()[FloorIndex];
				AutoFloorShifts.Add({ Floor.Box, Floor.Shift, Method, ShiftFound.NumAgreeingGroups, GetAreas()[ReferenceIndex].Box,
					GetAreas()[ReferenceIndex].Shift });
				LinedUpDescriptions.Add(FString::Printf(TEXT("%s by %s"), *Floor.Name,
					*DescribeLineUpEvidence(Method == EFloorLineUpMethod::GridLabels, ShiftFound.NumAgreeingGroups)));
				bLinedUp = true;
			}
			if (!bLinedUp) {
				continue;
			}
			LinedUpFloorIndices.Add(FloorIndex);
			WaitingFloorIndices.RemoveAt(WaitingIndex--);
			bProgress = true;
			if (Method == EFloorLineUpMethod::EscalatorCopies) {
				break;
			}
		}
		return bProgress;
	};
	while (!WaitingFloorIndices.IsEmpty() && (LineUpOnePass(EFloorLineUpMethod::GridLabels) || LineUpOnePass(EFloorLineUpMethod::EscalatorCopies))) {
		// Each pass lined up a floor: grid labels again first, the new floor may share some with the waiting ones
	}

	if (OutMessage) {
		TArray<FString> NotLinedUp;
		for (const int32 FloorIndex : WaitingFloorIndices) {
			NotLinedUp.Add(GetAreas()[FloorIndex].Name);
		}
		*OutMessage = LinedUpDescriptions.IsEmpty()
			? FString(TEXT("No floor lined up: no grid labels or escalators drawn on two plans that put them over each other. Use Align floors"))
			: FString::Printf(TEXT("Lined up %s%s"), *FString::Join(LinedUpDescriptions, TEXT(", ")), NotLinedUp.IsEmpty() ? TEXT("")
				: *FString::Printf(TEXT("; not %s (use Align floors)"), *FString::Join(NotLinedUp, TEXT(", "))));
	}
	return AutoFloorShifts.Num();
}

void USiteImportSubsystem::RebaseFloorShifts(int32 MainFloorIndex) {
	const TArray<FImportArea>& Areas = GetAreas();
	if (!Areas.IsValidIndex(MainFloorIndex)) {
		return;
	}
	const FVector2D MainShift = Areas[MainFloorIndex].Shift;
	if (MainShift.IsZero() || AutoFloorShiftsRevision != FloorplanRevision) {
		return;
	}
	// The floors lined up together: each with a line-up still holding, and the floors they were lined up onto
	TArray<int32> GroupFloorIndices;
	TArray<int32> GroupLineUpIndices;	// per floor of GroupFloorIndices, its line-up (INDEX_NONE: the one the others were lined up from)
	for (const int32 FloorIndex : SiteImport::GetFloorAreaIndices(Areas)) {
		const int32 LineUpIndex = FindAutoFloorShiftIndex(Areas[FloorIndex]);
		if (LineUpIndex == INDEX_NONE) {
			continue;
		}
		GroupFloorIndices.Add(FloorIndex);
		GroupLineUpIndices.Add(LineUpIndex);
		const int32 ReferenceIndex = FindAreaByBox(Areas, AutoFloorShifts[LineUpIndex].ReferenceBox);
		if (Areas.IsValidIndex(ReferenceIndex) && !GroupFloorIndices.Contains(ReferenceIndex) && FindAutoFloorShiftIndex(Areas[ReferenceIndex]) == INDEX_NONE) {
			GroupFloorIndices.Add(ReferenceIndex);
			GroupLineUpIndices.Add(INDEX_NONE);
		}
	}
	// Only the main floor's group moves, and only if every shift stays in bounds (clamped, they'd no longer line up)
	const bool bInBounds = !GroupFloorIndices.ContainsByPredicate([&Areas, &MainShift](int32 FloorIndex) {
		return (Areas[FloorIndex].Shift - MainShift).GetAbsMax() > SiteImport::MaxFloorShiftMetres;
	});
	if (!GroupFloorIndices.Contains(MainFloorIndex) || !bInBounds) {
		return;
	}
	for (int32 Index = 0; Index < GroupFloorIndices.Num(); ++Index) {
		const int32 FloorIndex = GroupFloorIndices[Index];
		SetFloorShift(FloorIndex, Areas[FloorIndex].Shift - MainShift);
		if (GroupLineUpIndices[Index] != INDEX_NONE) {
			FAutoFloorShift& LineUp = AutoFloorShifts[GroupLineUpIndices[Index]];
			LineUp.Shift = Areas[FloorIndex].Shift;
			LineUp.ReferenceShift -= MainShift;
		}
	}
	// The line-ups from the main floor to the floor the others started from are reversed: each floor on that way is then
	// lined up onto the next one towards the main floor, by the same labels or escalators
	TArray<FAutoFloorShift> ReversedLineUps;
	for (int32 LineUpIndex = FindAutoFloorShiftIndex(Areas[MainFloorIndex]); LineUpIndex != INDEX_NONE;) {
		const FAutoFloorShift LineUp = AutoFloorShifts[LineUpIndex];
		AutoFloorShifts.RemoveAt(LineUpIndex);
		FAutoFloorShift& ReversedLineUp = ReversedLineUps.Add_GetRef(LineUp);
		Swap(ReversedLineUp.FloorBox, ReversedLineUp.ReferenceBox);
		Swap(ReversedLineUp.Shift, ReversedLineUp.ReferenceShift);
		const int32 ReferenceIndex = FindAreaByBox(Areas, LineUp.ReferenceBox);
		LineUpIndex = Areas.IsValidIndex(ReferenceIndex) ? FindAutoFloorShiftIndex(Areas[ReferenceIndex]) : INDEX_NONE;
	}
	AutoFloorShifts.Append(ReversedLineUps);
}

int32 USiteImportSubsystem::FindAutoFloorShiftIndex(const FImportArea& Floor) const {
	if (AutoFloorShiftsRevision != FloorplanRevision) {
		return INDEX_NONE;
	}
	const TArray<FImportArea>& Areas = GetAreas();
	return AutoFloorShifts.IndexOfByPredicate([&Floor, &Areas](const FAutoFloorShift& LineUp) {
		const int32 ReferenceIndex = FindAreaByBox(Areas, LineUp.ReferenceBox);
		return SiteImport::IsSameBox(LineUp.FloorBox, Floor.Box) && LineUp.Shift.Equals(Floor.Shift, 1e-6)
			&& Areas.IsValidIndex(ReferenceIndex) && LineUp.ReferenceShift.Equals(Areas[ReferenceIndex].Shift, 1e-6);
	});
}

const USiteImportSubsystem::FAutoFloorShift* USiteImportSubsystem::FindAutoFloorShift(const FImportArea& Floor) const {
	const int32 Index = FindAutoFloorShiftIndex(Floor);
	return Index == INDEX_NONE ? nullptr : &AutoFloorShifts[Index];
}

TArray<FWallBox> USiteImportSubsystem::GetEscalatorOutlines(int32 AreaIndex) const {
	TArray<FWallBox> Outlines;
	if (!bIsDrawing || !GetAreas().IsValidIndex(AreaIndex)) {
		return Outlines;
	}
	// The floor's objects as the build makes them, before they're moved to where the floor is
	FSiteImportBuild FloorBuild;
	FSiteImportFloor ScratchFloor;
	FString ScratchMessage;
	if (!BuildDrawingObjects(AreaIndex, MakeFloorDrawingSettings(AreaIndex), FloorBuild, ScratchFloor, ScratchMessage)) {
		return Outlines;
	}
	for (const FDxfObject& Object : FloorBuild.Objects) {
		if (Object.Role == EDxfLayerRole::Escalators) {
			Outlines.Add(Object.Box);
		}
	}
	return Outlines;
}

void USiteImportSubsystem::AlignSectionDatums(int32 MainSideAreaIndex) {
	const FShapeLevelMatches Matches = MatchShapesToLevels();
	for (const int32 SideIndex : GetSideAreasWithLevels(GetAreas())) {
		if (SideIndex == MainSideAreaIndex) {
			continue;
		}
		// A shape meeting one level of each: that level of this section is as high as the main section's
		for (const TPair<int32, TArray<FShapeLevelMatch>>& Shape : Matches) {
			const TArray<FShapeLevelMatch> OnMain = Shape.Value.FilterByPredicate([MainSideAreaIndex](const FShapeLevelMatch& Match) {
				return Match.Level.SideAreaIndex == MainSideAreaIndex;
			});
			const TArray<FShapeLevelMatch> OnThis = Shape.Value.FilterByPredicate([SideIndex](const FShapeLevelMatch& Match) {
				return Match.Level.SideAreaIndex == SideIndex;
			});
			if (OnMain.Num() == 1 && OnThis.Num() == 1) {
				SetSectionDatum(SideIndex, OnThis[0].Level.LevelIndex, OnMain[0].Height);
				break;
			}
		}
	}
}

TArray<int32> USiteImportSubsystem::FindUnalignedSections() const {
	const TArray<int32> Sides = GetSideAreasWithLevels(GetAreas());
	if (Sides.Num() < 2) {
		return TArray<int32>();
	}
	// Worked out again only when the settings or the drawing changed: the Simple view asks every frame, and matching
	// the shapes to two sections' levels scans the drawing's lines
	if (UnalignedSectionsRevision == FloorplanRevision && UnalignedSectionsKey == DrawingSettings) {
		return UnalignedSections;
	}
	UnalignedSectionsRevision = FloorplanRevision;
	UnalignedSectionsKey = DrawingSettings;
	// Sections tied by a shape meeting a level of each at the same height, spread from the main floor's section (or the
	// first): those not reached are heights from another zero
	const FShapeLevelMatches Matches = MatchShapesToLevels();
	const TArray<FImportArea>& Areas = GetAreas();
	const int32 MainFloorIndex = GetImportArea();
	const int32 MainSideAreaIndex = Areas.IsValidIndex(MainFloorIndex) && Areas[MainFloorIndex].IsHeightFromLevel()
		? Areas[MainFloorIndex].HeightFrom.SideAreaIndex : Sides[0];
	TSet<int32> TiedSideAreas = { MainSideAreaIndex };
	for (bool bGrew = true; bGrew;) {
		bGrew = false;
		for (const TPair<int32, TArray<FShapeLevelMatch>>& Shape : Matches) {
			for (const FShapeLevelMatch& TiedMatch : Shape.Value) {
				for (const FShapeLevelMatch& OtherMatch : Shape.Value) {
					if (TiedSideAreas.Contains(TiedMatch.Level.SideAreaIndex) && !TiedSideAreas.Contains(OtherMatch.Level.SideAreaIndex)
						&& FMath::Abs(TiedMatch.Height - OtherMatch.Height) < SiteImport::SameHeightMetres) {
						TiedSideAreas.Add(OtherMatch.Level.SideAreaIndex);
						bGrew = true;
					}
				}
			}
		}
	}
	UnalignedSections = Sides.FilterByPredicate([&TiedSideAreas](int32 Side) { return !TiedSideAreas.Contains(Side); });
	return UnalignedSections;
}

bool USiteImportSubsystem::IsSingleLineLevelGuess(const FImportArea& SideArea) const {
	if (AutoSetUpRevision != FloorplanRevision) {
		return false;
	}
	const TArray<double> Ys = GetSortedLevelYs(SideArea);
	return SingleLineLevelGuesses.ContainsByPredicate([&SideArea, &Ys](const FSingleLineLevelGuess& Guess) {
		return SiteImport::IsSameBox(Guess.SideAreaBox, SideArea.Box) && Guess.Ys == Ys;
	});
}

TArray<FSiteImportFinding> USiteImportSubsystem::GetSetUpFindings() const {
	TArray<FSiteImportFinding> Findings;
	if (!HasFloorplan()) {
		return Findings;
	}
	auto Add = [&Findings](ESiteImportFindingState State, const FString& Text, ESiteImportFix Fix, int32 AreaIndex = INDEX_NONE) {
		FSiteImportFinding& Finding = Findings.AddDefaulted_GetRef();
		Finding.State = State;
		Finding.Text = Text;
		Finding.Fix = Fix;
		Finding.AreaIndex = AreaIndex;
	};
	const TArray<FImportArea>& Areas = GetAreas();

	// --- The drawing's units and wall layers
	if (bIsDrawing) {
		if (ShouldSuggestMetres()) {
			Add(ESiteImportFindingState::Missing, TEXT("The drawing is tiny in its file's units: it's probably drawn in metres"), ESiteImportFix::Units);
		} else if (DrawingPlanSize.GetMax() < MinDrawingSizeMetres) {
			Add(ESiteImportFindingState::Missing, FString::Printf(TEXT("The walls are under %s across: check the drawing's units"),
				*MetresText(MinDrawingSizeMetres)), ESiteImportFix::Units);
		}
		if (DrawingSettings.WallLayers.IsEmpty()) {
			Add(ESiteImportFindingState::Missing, TEXT("No layer was taken for walls: choose the layer the walls are drawn on"), ESiteImportFix::Layers);
		} else {
			Add(ESiteImportFindingState::Ok, FString::Printf(TEXT("Walls from layer%s %s; other objects from their layers"),
				DrawingSettings.WallLayers.Num() > 1 ? TEXT("s") : TEXT(""), *FString::Join(DrawingSettings.WallLayers, TEXT(", "))), ESiteImportFix::Layers);
		}
	}

	// --- The floors and their heights
	const TArray<int32> Floors = GetFloorsByHeight(Areas);
	const int32 MainFloorIndex = GetImportArea();
	if (Floors.IsEmpty()) {
		if (!Areas.IsEmpty()) {
			Add(ESiteImportFindingState::Missing, TEXT("No plan is marked to make the station from"), ESiteImportFix::Areas);
		} else if (bIsDrawing) {
			Add(ESiteImportFindingState::Check, TEXT("One floor: the whole drawing at 0 m (no separate plans found)"), ESiteImportFix::Areas);
		} else {
			Add(ESiteImportFindingState::Ok, TEXT("One floor: the whole picture"), ESiteImportFix::Areas);
		}
		return Findings;
	}
	TArray<FString> FloorTexts;
	for (const int32 Index : Floors) {
		FloorTexts.Add(FString::Printf(TEXT("%s %s"), *Areas[Index].Name, *MetresText(Areas[Index].FloorHeight)));
	}
	const FString FloorsText = FString::Printf(TEXT("%s: %s"), *CountOf(Floors.Num(), TEXT("floor"), TEXT("floors")), *FString::Join(FloorTexts, TEXT(", ")));
	// One plan and nothing else in a drawing: often several views drawn touching (or in a sheet's border) taken as one
	if (bIsDrawing && Areas.Num() == 1) {
		Add(ESiteImportFindingState::Check, FString::Printf(TEXT("%s. Only one plan %s: if the drawing holds several plans or sections, mark them"),
			*FloorsText, HasAutoSetUpRun() ? TEXT("was found") : TEXT("is marked")), ESiteImportFix::Areas);
	} else {
		Add(ESiteImportFindingState::Ok, FloorsText, ESiteImportFix::Areas);
	}

	if (bIsDrawing && Floors.Num() > 1) {
		const TArray<int32> SidesWithLevels = GetSideAreasWithLevels(Areas);
		const TArray<int32> Unaligned = FindUnalignedSections();
		for (const int32 Index : SidesWithLevels) {
			const FImportArea& SideArea = Areas[Index];
			TArray<double> Heights;
			for (int32 Level = 0; Level < SideArea.SectionLevels.Num(); ++Level) {
				Heights.Add(GetSectionLevelHeight(Index, Level));
			}
			Heights.Sort();
			const FString HeightsText = FString::JoinBy(Heights, TEXT(" / "), [](double Height) { return MetresText(Height); });
			const FSectionFit Fit = GetSectionFit(Index);
			if (Unaligned.Contains(Index)) {
				Add(ESiteImportFindingState::Check, FString::Printf(TEXT("Heights from %s (%s) may not line up with the other sections': check them"),
					*SideArea.Name, *HeightsText), ESiteImportFix::Levels, Index);
			} else if (IsSingleLineLevelGuess(SideArea) || Fit.bAmbiguous || !Fit.IsFound()) {
				Add(ESiteImportFindingState::Check, FString::Printf(TEXT("Heights from %s (%s): not sure of them, check them"), *SideArea.Name, *HeightsText),
					ESiteImportFix::Levels, Index);
			} else {
				Add(ESiteImportFindingState::Ok, FString::Printf(TEXT("Heights from %s: %s"), *SideArea.Name, *HeightsText), ESiteImportFix::Levels, Index);
			}
		}
		// A floor at 0 m only for want of a level (the main floor too, when the others' heights came from one)
		const bool bAnyFloorLinked = Floors.ContainsByPredicate([&Areas](int32 Index) { return Areas[Index].IsHeightFromLevel(); });
		for (const int32 Index : Floors) {
			const FImportArea& Floor = Areas[Index];
			const bool bNoHeight = !Floor.IsHeightFromLevel() && FMath::Abs(Floor.FloorHeight) < SiteImport::MinSlabFloorHeightMetres;
			if (bNoHeight && (Index != MainFloorIndex || bAnyFloorLinked)) {
				Add(ESiteImportFindingState::Check, !SidesWithLevels.IsEmpty()
					? FString::Printf(TEXT("%s: no height found for it in the section (0 m now)"), *Floor.Name)
					: FString::Printf(TEXT("%s: no section in the drawing to give its height (0 m now)"), *Floor.Name),
					ESiteImportFix::FloorHeight, Index);
			}
		}
	}

	// --- Where each floor sits over the main one: a plan drawn beside it must be moved onto it
	if (Areas.IsValidIndex(MainFloorIndex)) {
		const FImportArea& MainFloor = Areas[MainFloorIndex];
		for (const int32 Index : Floors) {
			const FImportArea& Floor = Areas[Index];
			if (Index == MainFloorIndex) {
				continue;
			}
			if (const FAutoFloorShift* LineUp = FindAutoFloorShift(Floor)) {
				const int32 ReferenceIndex = FindAreaByBox(Areas, LineUp->ReferenceBox);
				const FString OntoName = Areas.IsValidIndex(ReferenceIndex) ? Areas[ReferenceIndex].Name : MainFloor.Name;
				const FString Evidence = DescribeLineUpEvidence(LineUp->Method == EFloorLineUpMethod::GridLabels, LineUp->NumAgreeingGroups);
				if (LineUp->NumAgreeingGroups >= 2) {
					Add(ESiteImportFindingState::Ok, FString::Printf(TEXT("%s lined up over %s by %s"), *Floor.Name, *OntoName, *Evidence),
						ESiteImportFix::FloorShift, Index);
				} else {
					Add(ESiteImportFindingState::Check, FString::Printf(TEXT("%s lined up over %s by %s only: check where it sits"), *Floor.Name, *OntoName,
						*Evidence), ESiteImportFix::FloorShift, Index);
				}
			} else if (!Floor.Shift.IsNearlyZero(0.005)) {
				Add(ESiteImportFindingState::Ok, FString::Printf(TEXT("%s moved %.2f m right, %.2f m up onto %s"), *Floor.Name, Floor.Shift.X, Floor.Shift.Y,
					*MainFloor.Name), ESiteImportFix::FloorShift, Index);
			} else if (!Floor.Box.Intersect(MainFloor.Box)) {
				Add(ESiteImportFindingState::Check, FString::Printf(TEXT("%s is drawn beside %s: set where it sits over it"), *Floor.Name, *MainFloor.Name),
					ESiteImportFix::FloorShift, Index);
			}
		}
	}
	return Findings;
}
