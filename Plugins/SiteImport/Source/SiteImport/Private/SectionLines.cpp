#include "SectionLines.h"

#include "DxfSource.h"

namespace SiteImport {
	TArray<FSectionLine> FindSectionLines(const FDxfDrawing& Drawing, const FBox2D& SideBox) {
		TArray<FSectionLine> Lines;
		if (!SideBox.bIsValid) {
			return Lines;
		}
		const double MaxSlope = FMath::Tan(FMath::DegreesToRadians(MaxSectionLineAngleDegrees));
		for (const FDxfSegment& Segment : Drawing.Segments) {
			const FVector2D Delta = Segment.B - Segment.A;
			const double Run = FMath::Abs(Delta.X);
			if (Run <= UE_DOUBLE_SMALL_NUMBER || FMath::Abs(Delta.Y) > Run * MaxSlope) {
				continue;
			}
			const double Y = (Segment.A.Y + Segment.B.Y) * 0.5;
			const double MinX = FMath::Max(FMath::Min(Segment.A.X, Segment.B.X), SideBox.Min.X);
			const double MaxX = FMath::Min(FMath::Max(Segment.A.X, Segment.B.X), SideBox.Max.X);
			if (Y < SideBox.Min.Y || Y > SideBox.Max.Y || MinX > MaxX) {
				continue;
			}
			Lines.Add({ Y, MinX, MaxX });
		}
		return Lines;
	}

	bool SnapToSectionLine(TConstArrayView<FSectionLine> Lines, const FVector2D& Point, double ToleranceUnits, double MetresPerUnit, double& OutY) {
		if (MetresPerUnit <= 0.0) {
			return false;
		}
		const FSectionLine* Nearest = nullptr;
		double NearestDistanceSquared = FMath::Square(ToleranceUnits);
		for (const FSectionLine& Line : Lines) {
			const double BeyondEndUnits = FMath::Max3(Line.MinX - Point.X, 0.0, Point.X - Line.MaxX);
			const double DistanceSquared = FMath::Square(BeyondEndUnits) + FMath::Square(Point.Y - Line.Y);
			if (DistanceSquared <= NearestDistanceSquared) {
				NearestDistanceSquared = DistanceSquared;
				Nearest = &Line;
			}
		}
		if (!Nearest) {
			return false;
		}
		// A slab drawn as two lines of about the same span: its top is where people walk
		const double MaxThicknessUnits = MaxSlabDrawnThicknessMetres / MetresPerUnit;
		const double SameLineUnits = 0.001 / MetresPerUnit;	// a millimetre
		double SnappedY = Nearest->Y;
		for (const FSectionLine& Line : Lines) {
			const double HeightAboveUnits = Line.Y - Nearest->Y;
			if (HeightAboveUnits <= SameLineUnits || HeightAboveUnits > MaxThicknessUnits || Line.Y <= SnappedY) {
				continue;
			}
			const double OverlapUnits = FMath::Min(Line.MaxX, Nearest->MaxX) - FMath::Max(Line.MinX, Nearest->MinX);
			if (OverlapUnits >= SlabLinesOverlap * Nearest->GetLength() && OverlapUnits >= SlabLinesOverlap * Line.GetLength()) {
				SnappedY = Line.Y;
			}
		}
		OutY = SnappedY;
		return true;
	}
}
