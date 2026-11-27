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
		OutY = GetSlabTopY(Lines, *Nearest, MetresPerUnit);
		return true;
	}

	const FSectionLine* FindSlabTopLine(TConstArrayView<FSectionLine> Lines, const FSectionLine& Line, double MetresPerUnit) {
		if (MetresPerUnit <= 0.0) {
			return nullptr;
		}
		// A slab drawn as two lines of about the same span: its top is where people walk
		const double MaxThicknessUnits = MaxSlabDrawnThicknessMetres / MetresPerUnit;
		const double SameLineUnits = 0.001 / MetresPerUnit;	// a millimetre
		const FSectionLine* Top = nullptr;
		for (const FSectionLine& Other : Lines) {
			const double HeightAboveUnits = Other.Y - Line.Y;
			if (HeightAboveUnits <= SameLineUnits || HeightAboveUnits > MaxThicknessUnits || (Top && Other.Y <= Top->Y)) {
				continue;
			}
			const double OverlapUnits = FMath::Min(Other.MaxX, Line.MaxX) - FMath::Max(Other.MinX, Line.MinX);
			if (OverlapUnits >= SlabLinesOverlap * Line.GetLength() && OverlapUnits >= SlabLinesOverlap * Other.GetLength()) {
				Top = &Other;
			}
		}
		return Top;
	}

	double GetSlabTopY(TConstArrayView<FSectionLine> Lines, const FSectionLine& Line, double MetresPerUnit) {
		const FSectionLine* Top = FindSlabTopLine(Lines, Line, MetresPerUnit);
		return Top ? Top->Y : Line.Y;
	}
}
