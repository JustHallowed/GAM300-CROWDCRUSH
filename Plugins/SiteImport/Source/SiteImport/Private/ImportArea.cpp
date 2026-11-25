#include "ImportArea.h"

#include "FloorplanImage.h"

bool FImportArea::operator==(const FImportArea& Other) const {
	return Name == Other.Name && Kind == Other.Kind && SiteImport::IsSameBox(Box, Other.Box) && FloorHeight == Other.FloorHeight
		&& Shift == Other.Shift;
}

namespace SiteImport {
	bool IsSameBox(const FBox2D& A, const FBox2D& B) {
		return A.bIsValid == B.bIsValid && (!A.bIsValid || (A.Min == B.Min && A.Max == B.Max));
	}

	void SanitizeImportAreas(TArray<FImportArea>& Areas, int32& ImportArea, FBox2D& KeepArea, const FBox2D& Bounds) {
		TArray<FImportArea> Kept;
		int32 NewImport = INDEX_NONE;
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
			auto Clamp = [](double Value, double Most) { return FMath::IsFinite(Value) ? FMath::Clamp(Value, -Most, Most) : 0.0; };
			Area.FloorHeight = Clamp(Area.FloorHeight, MaxFloorHeightMetres);
			Area.Shift = FVector2D(Clamp(Area.Shift.X, MaxFloorShiftMetres), Clamp(Area.Shift.Y, MaxFloorShiftMetres));
			const int32 KeptIndex = Kept.Add(MoveTemp(Area));
			if (Index == ImportArea) {
				NewImport = KeptIndex;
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

	bool HasAreasButNoTop(const TArray<FImportArea>& Areas, int32 ImportArea) {
		return !Areas.IsEmpty() && !Areas.IsValidIndex(ImportArea);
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

	FVector GetFloorOffsetMetres(const FImportArea& Floor) {
		return Floor.Kind == EImportAreaKind::Top ? FVector(Floor.Shift.Y, Floor.Shift.X, Floor.FloorHeight) : FVector::ZeroVector;
	}

	void FloorToWorld(FWallBox& Wall, const FImportArea& Floor) {
		Wall.BottomCentre += GetFloorOffsetMetres(Floor);
	}

	FString FormatFloorHeight(double Metres) {
		return FString::Printf(TEXT("%s m"), *FString::SanitizeFloat(FMath::RoundToDouble(Metres * 100.0) / 100.0, 0));
	}
}
