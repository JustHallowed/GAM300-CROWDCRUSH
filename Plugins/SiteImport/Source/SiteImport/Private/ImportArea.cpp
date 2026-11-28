#include "ImportArea.h"

#include "FloorplanImage.h"

bool FImportArea::operator==(const FImportArea& Other) const {
	return Name == Other.Name && Kind == Other.Kind && SiteImport::IsSameBox(Box, Other.Box) && FloorHeight == Other.FloorHeight
		&& Shift == Other.Shift && SectionLevels == Other.SectionLevels && DatumLevelIndex == Other.DatumLevelIndex
		&& DatumHeight == Other.DatumHeight && SectionDirection == Other.SectionDirection && HeightFrom == Other.HeightFrom;
}

namespace {
	double ClampFinite(double Value, double Most) {
		return FMath::IsFinite(Value) ? FMath::Clamp(Value, -Most, Most) : 0.0;
	}

	bool IsKnownSectionDirection(ESectionDirection Direction) {
		if (Direction == ESectionDirection::Auto) {
			return true;
		}
		for (const ESectionDirection Known : SiteImport::AllSectionDirections) {
			if (Known == Direction) {
				return true;
			}
		}
		return false;
	}

	/** Index Old after removing index Removed: INDEX_NONE if it was the one removed */
	int32 IndexAfterRemoving(int32 Old, int32 Removed) {
		return Old == Removed ? INDEX_NONE : (Old > Removed ? Old - 1 : Old);
	}
}

namespace SiteImport {
	bool IsSameBox(const FBox2D& A, const FBox2D& B) {
		return A.bIsValid == B.bIsValid && (!A.bIsValid || (A.Min == B.Min && A.Max == B.Max));
	}

	void SanitizeImportAreas(TArray<FImportArea>& Areas, int32& ImportArea, FBox2D& KeepArea, const FBox2D& Bounds) {
		TArray<FImportArea> Kept;
		int32 NewImport = INDEX_NONE;
		// Where each area and each of its section levels went (INDEX_NONE: dropped), for the floors' links to them
		TArray<int32> NewAreaIndices;
		TArray<TArray<int32>> NewLevelIndices;
		NewAreaIndices.Init(INDEX_NONE, Areas.Num());
		NewLevelIndices.SetNum(Areas.Num());
		for (int32 Index = 0; Index < Areas.Num() && Kept.Num() < MaxImportAreas; ++Index) {
			FImportArea Area = Areas[Index];
			if (Bounds.bIsValid && IsUsableArea(Area.Box)) {
				Area.Box = Area.Box.Overlap(Bounds);
			}
			if (!IsUsableArea(Area.Box)) {
				continue;
			}
			if (Area.Kind != EImportAreaKind::Top && Area.Kind != EImportAreaKind::Side) {
				Area.Kind = EImportAreaKind::Top;	// an unknown value read from a file
			}
			Area.FloorHeight = ClampFinite(Area.FloorHeight, MaxFloorHeightMetres);
			Area.Shift = FVector2D(ClampFinite(Area.Shift.X, MaxFloorShiftMetres), ClampFinite(Area.Shift.Y, MaxFloorShiftMetres));
			Area.DatumHeight = ClampFinite(Area.DatumHeight, MaxFloorHeightMetres);
			if (!IsKnownSectionDirection(Area.SectionDirection)) {
				Area.SectionDirection = ESectionDirection::Auto;	// an unknown value read from a file
			}
			// Section levels: numbers only, at most MaxSectionLevels; the datum one of them (the first if it isn't)
			TArray<FSectionLevel> KeptLevels;
			TArray<int32>& NewLevels = NewLevelIndices[Index];
			NewLevels.Init(INDEX_NONE, Area.SectionLevels.Num());
			for (int32 LevelIndex = 0; LevelIndex < Area.SectionLevels.Num() && KeptLevels.Num() < MaxSectionLevels; ++LevelIndex) {
				if (FMath::IsFinite(Area.SectionLevels[LevelIndex].Y)) {
					NewLevels[LevelIndex] = KeptLevels.Add(Area.SectionLevels[LevelIndex]);
				}
			}
			const int32 OldDatum = Area.DatumLevelIndex;
			Area.SectionLevels = MoveTemp(KeptLevels);
			Area.DatumLevelIndex = NewLevels.IsValidIndex(OldDatum) && NewLevels[OldDatum] != INDEX_NONE ? NewLevels[OldDatum] : 0;
			const int32 KeptIndex = Kept.Add(MoveTemp(Area));
			NewAreaIndices[Index] = KeptIndex;
			if (Index == ImportArea) {
				NewImport = KeptIndex;
			}
		}
		// Floors' links to section levels: to where the side area and its level went, if both are still there; else undone
		for (FImportArea& Area : Kept) {
			if (!Area.IsHeightFromLevel()) {
				continue;
			}
			const int32 OldArea = Area.HeightFrom.SideAreaIndex;
			const int32 NewArea = NewAreaIndices.IsValidIndex(OldArea) ? NewAreaIndices[OldArea] : INDEX_NONE;
			const int32 NewLevel = NewArea != INDEX_NONE && NewLevelIndices[OldArea].IsValidIndex(Area.HeightFrom.LevelIndex)
				? NewLevelIndices[OldArea][Area.HeightFrom.LevelIndex] : INDEX_NONE;
			if (Area.Kind != EImportAreaKind::Top || NewLevel == INDEX_NONE || Kept[NewArea].Kind != EImportAreaKind::Side) {
				Area.UnlinkFromLevel();
			} else {
				Area.HeightFrom.SideAreaIndex = NewArea;
				Area.HeightFrom.LevelIndex = NewLevel;
			}
		}
		// The import area must be a top view: else the first top view, else none
		if (!Kept.IsValidIndex(NewImport) || Kept[NewImport].Kind != EImportAreaKind::Top) {
			NewImport = Kept.IndexOfByPredicate([](const FImportArea& Area) { return Area.Kind == EImportAreaKind::Top; });
		}
		Areas = MoveTemp(Kept);
		ImportArea = NewImport;
		if (!Areas.IsEmpty()) {
			KeepArea = Areas.IsValidIndex(ImportArea) ? Areas[ImportArea].Box : FBox2D(ForceInit);
		}
	}

	void RemoveImportArea(TArray<FImportArea>& Areas, int32 Index, int32& ImportArea) {
		if (!Areas.IsValidIndex(Index)) {
			return;
		}
		Areas.RemoveAt(Index);
		ImportArea = IndexAfterRemoving(ImportArea, Index);
		for (FImportArea& Area : Areas) {
			if (Area.HeightFrom.SideAreaIndex == Index) {
				Area.UnlinkFromLevel();
			} else if (Area.IsHeightFromLevel()) {
				Area.HeightFrom.SideAreaIndex = IndexAfterRemoving(Area.HeightFrom.SideAreaIndex, Index);
			}
		}
	}

	int32 AddSectionLevel(FImportArea& Side, double Y, double MetresPerUnit) {
		if (Side.Kind != EImportAreaKind::Side || !FMath::IsFinite(Y) || MetresPerUnit <= 0.0 || Side.SectionLevels.Num() >= MaxSectionLevels
			|| Side.SectionLevels.ContainsByPredicate([&](const FSectionLevel& Level) { return FMath::Abs(Level.Y - Y) * MetresPerUnit < SameSectionLevelMetres; })) {
			return INDEX_NONE;
		}
		if (Side.SectionLevels.IsEmpty()) {
			// The first is the datum at 0 m, whatever was set before its levels were all removed
			Side.DatumLevelIndex = 0;
			Side.DatumHeight = 0.0;
		}
		Side.SectionLevels.AddDefaulted_GetRef().Y = Y;
		return Side.SectionLevels.Num() - 1;
	}

	void RemoveSectionLevel(TArray<FImportArea>& Areas, int32 SideAreaIndex, int32 LevelIndex, double MetresPerUnit) {
		if (!Areas.IsValidIndex(SideAreaIndex) || !Areas[SideAreaIndex].SectionLevels.IsValidIndex(LevelIndex)) {
			return;
		}
		FImportArea& Side = Areas[SideAreaIndex];
		if (Side.DatumLevelIndex == LevelIndex) {
			// The first level that stays becomes the datum, at the height it had: no other level moves
			const int32 NewDatum = LevelIndex == 0 ? 1 : 0;
			if (Side.SectionLevels.IsValidIndex(NewDatum)) {
				Side.DatumHeight = ClampFinite(GetSectionLevelHeight(Side, NewDatum, MetresPerUnit), MaxFloorHeightMetres);
			}
			Side.DatumLevelIndex = NewDatum;
		}
		Side.SectionLevels.RemoveAt(LevelIndex);
		Side.DatumLevelIndex = FMath::Max(IndexAfterRemoving(Side.DatumLevelIndex, LevelIndex), 0);
		for (FImportArea& Area : Areas) {
			if (Area.HeightFrom.SideAreaIndex != SideAreaIndex) {
				continue;
			}
			if (Area.HeightFrom.LevelIndex == LevelIndex) {
				Area.UnlinkFromLevel();
			} else {
				Area.HeightFrom.LevelIndex = IndexAfterRemoving(Area.HeightFrom.LevelIndex, LevelIndex);
			}
		}
	}

	double GetSectionHeightAtY(const FImportArea& Side, double Y, double MetresPerUnit) {
		const TArray<FSectionLevel>& Levels = Side.SectionLevels;
		if (Levels.IsEmpty()) {
			return 0.0;	// the first level picked is the datum at 0 m (AddSectionLevel)
		}
		const int32 Datum = Levels.IsValidIndex(Side.DatumLevelIndex) ? Side.DatumLevelIndex : 0;
		return Side.DatumHeight + (Y - Levels[Datum].Y) * MetresPerUnit;
	}

	double GetSectionLevelHeight(const FImportArea& Side, int32 LevelIndex, double MetresPerUnit) {
		return Side.SectionLevels.IsValidIndex(LevelIndex) ? GetSectionHeightAtY(Side, Side.SectionLevels[LevelIndex].Y, MetresPerUnit) : 0.0;
	}

	void ApplySectionLevelHeights(TArray<FImportArea>& Areas, double MetresPerUnit) {
		for (FImportArea& Area : Areas) {
			if (Area.Kind == EImportAreaKind::Top && Area.IsHeightFromLevel() && Areas.IsValidIndex(Area.HeightFrom.SideAreaIndex)) {
				const FImportArea& Side = Areas[Area.HeightFrom.SideAreaIndex];
				Area.FloorHeight = ClampFinite(GetSectionLevelHeight(Side, Area.HeightFrom.LevelIndex, MetresPerUnit), MaxFloorHeightMetres);
			}
		}
	}

	bool HasAreasButNoTop(const TArray<FImportArea>& Areas, int32 ImportArea) {
		return !Areas.IsEmpty() && !Areas.IsValidIndex(ImportArea);
	}

	const TCHAR* GetSectionDirectionName(ESectionDirection Direction) {
		switch (Direction) {
		case ESectionDirection::Right: return TEXT("Right");
		case ESectionDirection::Left: return TEXT("Left");
		case ESectionDirection::Up: return TEXT("Up");
		case ESectionDirection::Down: return TEXT("Down");
		default: return TEXT("Auto");
		}
	}

	const TCHAR* GetAreaKindName(EImportAreaKind Kind) {
		return Kind == EImportAreaKind::Side ? TEXT("Side view") : TEXT("Top view");
	}

	const TCHAR* GetKeepAreaName(const TArray<FImportArea>& Areas) {
		return Areas.IsEmpty() ? TEXT("keep area") : TEXT("import area");
	}

	TArray<int32> GetFloorAreaIndices(const TArray<FImportArea>& Areas) {
		TArray<int32> Floors;
		for (int32 Index = 0; Index < Areas.Num(); ++Index) {
			if (Areas[Index].Kind == EImportAreaKind::Top) {
				Floors.Add(Index);
			}
		}
		return Floors;
	}

	bool IsFloorArea(const TArray<FImportArea>& Areas, int32 Index) {
		return Areas.IsValidIndex(Index) && Areas[Index].Kind == EImportAreaKind::Top;
	}

	int32 FindFloorAt(const FVector2D& Point, const TArray<FImportArea>& Areas) {
		return Areas.IndexOfByPredicate([&Point](const FImportArea& Area) { return Area.Kind == EImportAreaKind::Top && Area.Box.IsInsideOrOn(Point); });
	}

	FVector GetFloorOffsetMetres(const FImportArea& Floor) {
		return Floor.Kind == EImportAreaKind::Top ? FVector(Floor.Shift.Y, Floor.Shift.X, Floor.FloorHeight) : FVector::ZeroVector;
	}

	FVector2D GetShiftForWorldOffset(const FVector2D& WorldOffset) {
		return FVector2D(WorldOffset.Y, WorldOffset.X);
	}

	double GetPillarHeight(const TArray<FImportArea>& Areas, int32 AreaIndex, double TopFloorPillarHeight) {
		double Height = TopFloorPillarHeight;
		if (Areas.IsValidIndex(AreaIndex)) {
			const double FloorHeight = Areas[AreaIndex].FloorHeight;
			double Above = TNumericLimits<double>::Max();
			for (const int32 Index : GetFloorAreaIndices(Areas)) {
				if (Areas[Index].FloorHeight > FloorHeight + SameHeightMetres) {
					Above = FMath::Min(Above, Areas[Index].FloorHeight);
				}
			}
			if (Above < TNumericLimits<double>::Max()) {
				Height = Above - FloorHeight - SlabThicknessMetres;
			}
		}
		return FMath::Max(FMath::IsFinite(Height) ? Height : 0.0, 0.05);
	}

	void FloorToWorld(FWallBox& Wall, const FImportArea& Floor) {
		Wall.BottomCentre += GetFloorOffsetMetres(Floor);
	}

	FString FormatFloorHeight(double Metres) {
		return FString::Printf(TEXT("%s m"), *FString::SanitizeFloat(FMath::RoundToDouble(Metres * 100.0) / 100.0, 0));
	}
}
