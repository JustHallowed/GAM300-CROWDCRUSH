#include "FloorAlignment.h"

#include "DxfSource.h"

namespace SiteImport {
	namespace {
		/** The squared distance from P to the segment A-B */
		double DistanceToSegmentSquared(const FVector2D& P, const FVector2D& A, const FVector2D& B) {
			const FVector2D AB = B - A;
			const double LengthSquared = AB.SizeSquared();
			const double T = LengthSquared > 0.0 ? FMath::Clamp(FVector2D::DotProduct(P - A, AB) / LengthSquared, 0.0, 1.0) : 0.0;
			return FVector2D::DistSquared(P, A + AB * T);
		}

		/** Where the segments A-B and C-D cross, if they do (parallel ones never) */
		bool FindSegmentCrossing(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D, FVector2D& Out) {
			const FVector2D AB = B - A, CD = D - C;
			const double Denominator = FVector2D::CrossProduct(AB, CD);
			if (FMath::Abs(Denominator) <= UE_DOUBLE_SMALL_NUMBER * AB.Size() * CD.Size()) {
				return false;
			}
			const FVector2D AC = C - A;
			const double T = FVector2D::CrossProduct(AC, CD) / Denominator;
			const double U = FVector2D::CrossProduct(AC, AB) / Denominator;
			if (T < 0.0 || T > 1.0 || U < 0.0 || U > 1.0) {
				return false;
			}
			Out = A + AB * T;
			return true;
		}
	}

	FVector2D GetDrawingMetresPerSourceUnit(double MetresPerUnit) {
		return FVector2D(MetresPerUnit, MetresPerUnit);
	}

	FVector2D GetPictureMetresPerSourceUnit(const FVector2D& PictureSizeMetres) {
		return FVector2D(PictureSizeMetres.Y, -PictureSizeMetres.X);
	}

	FVector2D GetAlignedShift(const FVector2D& ReferenceShift, const FVector2D& PointOnFloor, const FVector2D& PointOnReference,
		const FVector2D& MetresPerSourceUnit) {
		return ReferenceShift + (PointOnReference - PointOnFloor) * MetresPerSourceUnit;
	}

	FVector2D GetShiftOffsetInSourceUnits(const FVector2D& FloorShift, const FVector2D& ReferenceShift, const FVector2D& MetresPerSourceUnit) {
		const FVector2D Metres = FloorShift - ReferenceShift;
		auto Divide = [](double Value, double PerUnit) { return FMath::Abs(PerUnit) > UE_DOUBLE_SMALL_NUMBER ? Value / PerUnit : 0.0; };
		return FVector2D(Divide(Metres.X, MetresPerSourceUnit.X), Divide(Metres.Y, MetresPerSourceUnit.Y));
	}

	FFloorAlignmentGeometry FindAlignmentGeometry(const FDxfDrawing& Drawing, const FBox2D& Box, double MetresPerUnit) {
		FFloorAlignmentGeometry Found;
		if (!Box.bIsValid || MetresPerUnit <= 0.0) {
			return Found;
		}
		Found.Box = Box;
		for (int32 Index = 0; Index < Drawing.Segments.Num(); ++Index) {
			const FDxfSegment& Segment = Drawing.Segments[Index];
			const bool bAInside = Box.IsInsideOrOn(Segment.A), bBInside = Box.IsInsideOrOn(Segment.B);
			// Across the box: its own box overlaps (a line passing a corner outside is kept too: it's only drawn and crossed)
			if (!bAInside && !bBInside && !Box.Intersect(FBox2D(Segment.A.ComponentMin(Segment.B), Segment.A.ComponentMax(Segment.B)))) {
				continue;
			}
			Found.SegmentIndices.Add(Index);
			if (bAInside) {
				Found.SnapPoints.Add(Segment.A);
			}
			if (bBInside) {
				Found.SnapPoints.Add(Segment.B);
			}
		}
		const double MaxShapeUnits = MaxSnapShapeMetres / MetresPerUnit;
		for (const FDxfShape& Shape : Drawing.Shapes) {
			if (Shape.Points.IsEmpty()) {
				continue;
			}
			const FBox2D Bounds(Shape.Points);
			const FVector2D Middle = Bounds.GetCenter();
			if (Bounds.GetSize().GetMax() <= MaxShapeUnits && Box.IsInsideOrOn(Middle)) {
				Found.SnapPoints.Add(Middle);
			}
		}
		return Found;
	}

	bool SnapToAlignmentPoint(const FDxfDrawing& Drawing, const FFloorAlignmentGeometry& Geometry, const FVector2D& Point, double ToleranceUnits,
		FVector2D& OutPoint) {
		if (!Geometry.Box.bIsValid || !(ToleranceUnits > 0.0)) {
			return false;
		}
		const double ToleranceSquared = FMath::Square(ToleranceUnits);
		double NearestSquared = ToleranceSquared;
		bool bFound = false;
		auto Consider = [&](const FVector2D& Candidate) {
			const double DistanceSquared = FVector2D::DistSquared(Candidate, Point);
			if (DistanceSquared <= NearestSquared) {
				NearestSquared = DistanceSquared;
				OutPoint = Candidate;
				bFound = true;
			}
		};
		for (const FVector2D& Candidate : Geometry.SnapPoints) {
			Consider(Candidate);
		}
		// Crossings of the lines near the click (grid lines, walls running through each other): of a hatch's many, the nearest
		struct FNearSegment {
			double DistanceSquared;
			int32 Index;
		};
		TArray<FNearSegment, TInlineAllocator<MaxSnapCrossingSegments>> Near;
		for (const int32 Index : Geometry.SegmentIndices) {
			if (!Drawing.Segments.IsValidIndex(Index)) {
				continue;
			}
			const double DistanceSquared = DistanceToSegmentSquared(Point, Drawing.Segments[Index].A, Drawing.Segments[Index].B);
			if (DistanceSquared <= ToleranceSquared) {
				Near.Add({ DistanceSquared, Index });
			}
		}
		if (Near.Num() > MaxSnapCrossingSegments) {
			Near.Sort([](const FNearSegment& A, const FNearSegment& B) { return A.DistanceSquared < B.DistanceSquared; });
			Near.SetNum(MaxSnapCrossingSegments);
		}
		for (int32 First = 0; First < Near.Num(); ++First) {
			const FDxfSegment& A = Drawing.Segments[Near[First].Index];
			for (int32 Second = First + 1; Second < Near.Num(); ++Second) {
				const FDxfSegment& B = Drawing.Segments[Near[Second].Index];
				FVector2D Crossing;
				if (FindSegmentCrossing(A.A, A.B, B.A, B.B, Crossing) && Geometry.Box.IsInsideOrOn(Crossing)) {
					Consider(Crossing);
				}
			}
		}
		return bFound;
	}
}
