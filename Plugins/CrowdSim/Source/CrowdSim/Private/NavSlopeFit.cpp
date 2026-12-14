// Fill out your copyright notice in the Description page of Project Settings.

#include "NavSlopeFit.h"

namespace NavSlopeFit
{
	bool MakePoly(const TArray<FVector>& verts, FSteepPoly& outPoly)
	{
		if (verts.Num() < 3) return false;

		// Newell's method: the polygon's normal even if the corners aren't perfectly flat. Its length is twice the area
		FVector normal{ FVector::ZeroVector };
		FVector sum{ FVector::ZeroVector };
		for (int32 i{}; i < verts.Num(); ++i) {
			const FVector& current{ verts[i] };
			const FVector& next{ verts[(i + 1) % verts.Num()] };
			normal.X += (current.Y - next.Y) * (current.Z + next.Z);
			normal.Y += (current.Z - next.Z) * (current.X + next.X);
			normal.Z += (current.X - next.X) * (current.Y + next.Y);
			sum += current;
		}

		const double length{ normal.Size() };
		if (length < 1.0) return false;

		normal /= length;
		if (normal.Z < 0.0) {
			normal = -normal;
		}

		outPoly.Verts = verts;
		outPoly.Normal = normal;
		outPoly.Centre = sum / static_cast<double>(verts.Num());
		outPoly.Area = static_cast<float>(length * 0.5);
		outPoly.AngleDegrees = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(normal.Z, 0.0, 1.0)));
		return true;
	}

	void Cluster(const TArray<FSteepPoly>& polys, float normalToleranceDegrees, TArray<TArray<int32>>& outClusters)
	{
		outClusters.Reset();
		const int32 count{ polys.Num() };
		if (count == 0) return;

		TArray<int32> parent;
		parent.SetNumUninitialized(count);
		for (int32 i{}; i < count; ++i) {
			parent[i] = i;
		}
		auto Find = [&parent](int32 x) {
			while (parent[x] != x) {
				parent[x] = parent[parent[x]];
				x = parent[x];
			}
			return x;
		};

		// Polygons next to each other share corners, so a corner lists the polygons that touch there
		TMap<FIntVector, TArray<int32, TInlineAllocator<8>>> atCorner;
		for (int32 i{}; i < count; ++i) {
			for (const FVector& corner : polys[i].Verts) {
				atCorner.FindOrAdd(FIntVector(FMath::RoundToInt32(corner.X), FMath::RoundToInt32(corner.Y), FMath::RoundToInt32(corner.Z))).Add(i);
			}
		}

		const double cosTolerance{ FMath::Cos(FMath::DegreesToRadians(static_cast<double>(normalToleranceDegrees))) };
		for (const TPair<FIntVector, TArray<int32, TInlineAllocator<8>>>& corner : atCorner) {
			const TArray<int32, TInlineAllocator<8>>& touching{ corner.Value };
			for (int32 a{}; a < touching.Num(); ++a) {
				for (int32 b{ a + 1 }; b < touching.Num(); ++b) {
					const int32 i{ touching[a] };
					const int32 j{ touching[b] };
					if (i != j && FVector::DotProduct(polys[i].Normal, polys[j].Normal) >= cosTolerance) {
						parent[Find(i)] = Find(j);
					}
				}
			}
		}

		TMap<int32, int32> clusterOfRoot;
		for (int32 i{}; i < count; ++i) {
			const int32 root{ Find(i) };
			int32 cluster{ INDEX_NONE };
			if (const int32* found{ clusterOfRoot.Find(root) }) {
				cluster = *found;
			}
			else {
				cluster = outClusters.AddDefaulted();
				clusterOfRoot.Add(root, cluster);
			}
			outClusters[cluster].Add(i);
		}
	}

	bool FitBoxes(const TArray<FSteepPoly>& polys, const TArray<int32>& members, const FFitSettings& settings, FFitResult& out)
	{
		out.Boxes.Reset();

		FVector weightedNormal{ FVector::ZeroVector };
		FVector cornerSum{ FVector::ZeroVector };
		double area{};
		int32 cornerCount{};
		for (const int32 index : members) {
			const FSteepPoly& poly{ polys[index] };
			weightedNormal += poly.Normal * poly.Area;
			area += poly.Area;
			for (const FVector& corner : poly.Verts) {
				cornerSum += corner;
				++cornerCount;
			}
		}

		const FVector normal{ weightedNormal.GetSafeNormal() };
		if (cornerCount == 0 || normal.IsNearlyZero()) return false;

		out.AngleDegrees = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(normal.Z, 0.0, 1.0)));
		out.Area = static_cast<float>(area);

		// The direction the slope runs in is the way its normal leans. The boxes are turned to face along it
		FVector axis{ normal.X, normal.Y, 0.0 };
		if (axis.SizeSquared() < 1e-6) {
			axis = FVector::XAxisVector;
		}
		else {
			axis.Normalize();
		}
		const FVector across{ -axis.Y, axis.X, 0.0 };

		// Measured from the slope's middle, in the horizontal plane (axis and across have no height, so the height of a point doesn't count)
		FVector origin{ cornerSum / static_cast<double>(cornerCount) };
		origin.Z = 0.0;
		auto AlongOf = [&](const FVector& p) { return FVector::DotProduct(p - origin, axis); };
		auto AcrossOf = [&](const FVector& p) { return FVector::DotProduct(p - origin, across); };

		double sMin{ TNumericLimits<double>::Max() };
		double sMax{ -TNumericLimits<double>::Max() };
		for (const int32 index : members) {
			for (const FVector& corner : polys[index].Verts) {
				const double s{ AlongOf(corner) };
				sMin = FMath::Min(sMin, s);
				sMax = FMath::Max(sMax, s);
			}
		}

		// Slices across the slope. Steeper means shorter, so each box stays thin
		const double tanAngle{ FMath::Tan(FMath::DegreesToRadians(static_cast<double>(out.AngleDegrees))) };
		double sliceLength{ settings.SliceLength };
		if (tanAngle > 0.1) {
			sliceLength = FMath::Min(sliceLength, settings.MaxSliceRise / tanAngle);
		}
		sliceLength = FMath::Max(sliceLength, 20.0);

		const int32 sliceCount{ FMath::Clamp(FMath::CeilToInt32((sMax - sMin) / sliceLength), 1, settings.MaxSlices) };
		const double width{ FMath::Max((sMax - sMin) / sliceCount, 1.0) };

		struct FSlice
		{
			double TMin{ TNumericLimits<double>::Max() };
			double TMax{ -TNumericLimits<double>::Max() };
			double ZMin{ TNumericLimits<double>::Max() };
			double ZMax{ -TNumericLimits<double>::Max() };
		};
		TArray<FSlice> slices;
		slices.SetNum(sliceCount);

		auto AddTo = [&](int32 slice, const FVector& p) {
			FSlice& s{ slices[slice] };
			const double t{ AcrossOf(p) };
			s.TMin = FMath::Min(s.TMin, t);
			s.TMax = FMath::Max(s.TMax, t);
			s.ZMin = FMath::Min(s.ZMin, p.Z);
			s.ZMax = FMath::Max(s.ZMax, p.Z);
		};

		// Each slice's size comes from the points of the polygons inside it: their corners, and where their edges cross
		// the slice's ends. A polygon is flat, so its highest and lowest point in a slice is one of these
		for (const int32 index : members) {
			const TArray<FVector>& verts{ polys[index].Verts };
			for (int32 e{}; e < verts.Num(); ++e) {
				const FVector& a{ verts[e] };
				const FVector& b{ verts[(e + 1) % verts.Num()] };
				const double sa{ AlongOf(a) };
				const double sb{ AlongOf(b) };

				// The corner itself. One exactly on the line between two slices belongs to both
				const double position{ (sa - sMin) / width };
				const int32 nearestLine{ FMath::RoundToInt32(position) };
				if (FMath::Abs(position - nearestLine) < 1e-4 && nearestLine >= 1 && nearestLine <= sliceCount - 1) {
					AddTo(nearestLine - 1, a);
					AddTo(nearestLine, a);
				}
				else {
					AddTo(FMath::Clamp(FMath::FloorToInt32(position), 0, sliceCount - 1), a);
				}

				// Where the edge crosses the lines between slices
				const double low{ FMath::Min(sa, sb) };
				const double high{ FMath::Max(sa, sb) };
				const int32 firstLine{ FMath::Max(1, FMath::CeilToInt32((low - sMin) / width)) };
				const int32 lastLine{ FMath::Min(sliceCount - 1, FMath::FloorToInt32((high - sMin) / width)) };
				for (int32 line{ firstLine }; line <= lastLine; ++line) {
					const double lineS{ sMin + line * width };
					if (lineS > low + 1e-4 && lineS < high - 1e-4) {
						const FVector crossing{ FMath::Lerp(a, b, (lineS - sa) / (sb - sa)) };
						AddTo(line - 1, crossing);
						AddTo(line, crossing);
					}
				}
			}
		}

		const FQuat rotation{ FRotator(0.0, FMath::RadiansToDegrees(FMath::Atan2(axis.Y, axis.X)), 0.0).Quaternion() };
		for (int32 k{}; k < sliceCount; ++k) {
			const FSlice& slice{ slices[k] };
			if (slice.TMin > slice.TMax) continue;	// nothing of the slope is in this slice

			const double sCentre{ sMin + (k + 0.5) * width };
			const double tCentre{ (slice.TMin + slice.TMax) * 0.5 };
			const double zCentre{ (slice.ZMin + slice.ZMax) * 0.5 };

			FNavBlockBox box;
			box.Transform = FTransform(rotation, origin + axis * sCentre + across * tCentre + FVector(0.0, 0.0, zCentre));
			box.HalfExtent = FVector(
				width * 0.5 + settings.Padding.X,
				(slice.TMax - slice.TMin) * 0.5 + settings.Padding.Y,
				(slice.ZMax - slice.ZMin) * 0.5 + settings.Padding.Z);
			out.Boxes.Add(box);
		}

		return !out.Boxes.IsEmpty();
	}
}
