#include "CrowdDensityField.h"

int32 FCrowdDensityField::FloorOf(double Z, double FloorHeightCm) {
	return FMath::FloorToInt32((Z + 0.5 * FloorHeightCm) / FloorHeightCm);
}

float FCrowdDensityField::DensityAt(const FVector& Location) const {
	if (People.IsEmpty() || CellCm <= 0.f) return 0.f;
	const FIntVector Cell(FMath::FloorToInt32(Location.X / CellCm), FMath::FloorToInt32(Location.Y / CellCm), FloorOf(Location.Z, FloorHeightCm));
	const float* Found{ People.Find(Cell) };
	return Found ? *Found : 0.f;
}

float FCrowdDensityField::OwnShareAt(const FVector& Position) const {
	if (CellCm <= 0.f) return 0.f;
	// The share Count gave the cell Position is in: of the four cells it splits over, that one's weight
	const double X{ Position.X / CellCm - 0.5 };
	const double Y{ Position.Y / CellCm - 0.5 };
	const int32 CellX{ FMath::FloorToInt32(X) };
	const int32 CellY{ FMath::FloorToInt32(Y) };
	const float FractionX{ float(X - CellX) };
	const float FractionY{ float(Y - CellY) };
	const bool bInRightCell{ FMath::FloorToInt32(Position.X / CellCm) != CellX };
	const bool bInUpperCell{ FMath::FloorToInt32(Position.Y / CellCm) != CellY };
	const float Weight{ (bInRightCell ? FractionX : 1.f - FractionX) * (bInUpperCell ? FractionY : 1.f - FractionY) };
	return Weight / FMath::Square(CellCm * 0.01f);
}

void FCrowdDensityField::Count(const FVector& Position) {
	// Cell centres are half a cell in from the cell's corner: the four whose centres surround the point share it by how near
	const double X{ Position.X / CellCm - 0.5 };
	const double Y{ Position.Y / CellCm - 0.5 };
	const int32 Floor{ FloorOf(Position.Z, FloorHeightCm) };
	const int32 CellX{ FMath::FloorToInt32(X) };
	const int32 CellY{ FMath::FloorToInt32(Y) };
	const float FractionX{ float(X - CellX) };
	const float FractionY{ float(Y - CellY) };
	for (int32 DY{}; DY < 2; ++DY) {
		for (int32 DX{}; DX < 2; ++DX) {
			const float Weight{ (DX ? FractionX : 1.f - FractionX) * (DY ? FractionY : 1.f - FractionY) };
			if (Weight > 0.f) People.FindOrAdd(FIntVector(CellX + DX, CellY + DY, Floor)) += Weight;
		}
	}
}

void FCrowdDensityField::ToPerSquareMetre() {
	const float AreaSquareMetres{ FMath::Square(CellCm * 0.01f) };
	for (TPair<FIntVector, float>& Cell : People) Cell.Value /= AreaSquareMetres;
}

TSharedRef<FCrowdDensityField> FCrowdDensityField::Build(TConstArrayView<FVector> Positions, float InCellCm, float InFloorHeightCm) {
	TSharedRef<FCrowdDensityField> Field{ MakeShared<FCrowdDensityField>() };
	Field->CellCm = FMath::Max(InCellCm, 1.f);
	Field->FloorHeightCm = FMath::Max(InFloorHeightCm, 1.f);
	Field->People.Reserve(Positions.Num() * 2);
	for (const FVector& Position : Positions) Field->Count(Position);
	Field->ToPerSquareMetre();
	return Field;
}
