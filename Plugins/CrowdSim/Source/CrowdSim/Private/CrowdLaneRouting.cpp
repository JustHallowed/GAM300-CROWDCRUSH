#include "CrowdLaneRouting.h"
#include "NavCorridor.h"
#include "ZoneGraphTypes.h"

namespace CrowdLaneRouting {
	namespace {
		// Path points are looked at this far apart (cm) to find where a path is inside a zone
		constexpr double PathSampleStep{ 25. };

		// Further above or below a zone's line than this (cm) is another floor
		constexpr double ZoneFloorHeight{ 100. };

		// A route's corridors are joined where they meet: a portal this close (cm) to the last is the same one
		constexpr double SamePortalDistance{ 1. };

		// The nearest point to Point on a polyline (2D): its segment, the point, and how far along the line it is
		struct FLinePoint {
			int32 Segment{ INDEX_NONE };
			FVector Location{ FVector::ZeroVector };
			double Along{};
			double DistanceSquared{ TNumericLimits<double>::Max() };
		};

		FLinePoint NearestOnLine(TConstArrayView<FVector> Line, const FVector& Point) {
			FLinePoint Nearest;
			double Along{};
			for (int32 i{}; i + 1 < Line.Num(); ++i) {
				const FVector2D Start{ Line[i] }, End{ Line[i + 1] };
				const FVector2D Segment{ End - Start };
				const double LengthSquared{ Segment.SizeSquared() };
				const double T{ LengthSquared > UE_SMALL_NUMBER ? FMath::Clamp(FVector2D::DotProduct(FVector2D(Point) - Start, Segment) / LengthSquared, 0., 1.) : 0. };
				const FVector OnLine{ FMath::Lerp(Line[i], Line[i + 1], T) };
				const double DistanceSquared{ FVector::DistSquared2D(OnLine, Point) };
				if (DistanceSquared < Nearest.DistanceSquared) {
					Nearest.Segment = i;
					Nearest.Location = OnLine;
					Nearest.Along = Along + FMath::Sqrt(LengthSquared) * T;
					Nearest.DistanceSquared = DistanceSquared;
				}
				Along += FMath::Sqrt(LengthSquared);
			}
			return Nearest;
		}

		// A portal across a lane at Location, its sides the lane's edges (Right: right of the lane's direction)
		FNavCorridorPortal LanePortal(const FVector& Location, const FVector& Right, double HalfWidth, bool bCorner) {
			FNavCorridorPortal Portal;
			Portal.Location = Location;
			Portal.Left = Location - Right * HalfWidth;
			Portal.Right = Location + Right * HalfWidth;
			Portal.bIsPathCorner = bCorner;
			return Portal;
		}
	}

	TArray<FVector> SamplePath(TConstArrayView<FVector> Path) {
		TArray<FVector> Samples;
		for (int32 i{}; i + 1 < Path.Num(); ++i) {
			const double Length{ FVector::Dist(Path[i], Path[i + 1]) };
			const int32 Steps{ FMath::Max(FMath::CeilToInt32(Length / PathSampleStep), 1) };
			for (int32 Step{}; Step < Steps; ++Step) Samples.Add(FMath::Lerp(Path[i], Path[i + 1], double(Step) / Steps));
		}
		if (!Path.IsEmpty()) Samples.Add(Path.Last());
		return Samples;
	}

	double DistanceAlong(TConstArrayView<FVector> Path, const FVector& Point) {
		return NearestOnLine(Path, Point).Along;
	}

	bool FindZoneRun(TConstArrayView<FVector> Samples, TConstArrayView<FVector> CentreLine, float Width, FCrowdZoneRun& OutRun) {
		OutRun = {};
		if (CentreLine.Num() < 2) return false;

		// The first stretch of the path inside the zone (within half its width of its line, on its floor)
		const double HalfWidth{ Width * 0.5 };
		const auto Inside = [&](const FVector& Point) {
			const FLinePoint OnLine{ NearestOnLine(CentreLine, Point) };
			return OnLine.DistanceSquared <= FMath::Square(HalfWidth) && FMath::Abs(OnLine.Location.Z - Point.Z) <= ZoneFloorHeight;
		};
		int32 First{ INDEX_NONE }, Last{ INDEX_NONE };
		for (int32 i{}; i < Samples.Num(); ++i) {
			if (Inside(Samples[i])) {
				if (First == INDEX_NONE) First = i;
				Last = i;
			}
			else if (First != INDEX_NONE) {
				if (double(Last - First) * PathSampleStep >= MinLaneStretch) break;
				// Crossing it, not along it: look for a later stretch
				First = Last = INDEX_NONE;
			}
		}
		if (First == INDEX_NONE || double(Last - First) * PathSampleStep < MinLaneStretch) return false;
		OutRun.PathIn = Samples[First];
		OutRun.PathOut = Samples[Last];
		OutRun.Direction = NearestOnLine(CentreLine, OutRun.PathOut).Along >= NearestOnLine(CentreLine, OutRun.PathIn).Along ? 1 : -1;
		return true;
	}

	TArray<FCrowdLaneCrossing> LanesForRun(const FCrowdZoneRun& Run, const FZoneGraphStorage& Storage) {
		// The lanes that run from where the path comes in to where it goes out (its way), nearest to it at both ends first
		TArray<FCrowdLaneCrossing> BestFirst;
		for (int32 LaneIndex{}; LaneIndex < Storage.Lanes.Num(); ++LaneIndex) {
			const FZoneLaneData& Lane{ Storage.Lanes[LaneIndex] };
			if (Lane.GetNumPoints() < 2) continue;
			const TConstArrayView<FVector> LanePoints{ MakeArrayView(Storage.LanePoints.GetData() + Lane.PointsBegin, Lane.GetNumPoints()) };
			const FLinePoint In{ NearestOnLine(LanePoints, Run.PathIn) };
			const FLinePoint Out{ NearestOnLine(LanePoints, Run.PathOut) };
			if (Out.Along - In.Along < MinLaneStretch * 0.5) continue;

			FCrowdLaneCrossing Crossing;
			Crossing.LaneIndex = LaneIndex;
			Crossing.EntrySegment = In.Segment;
			Crossing.Entry = In.Location;
			Crossing.ExitSegment = Out.Segment;
			Crossing.Exit = Out.Location;
			Crossing.PathDistance = FMath::Sqrt(In.DistanceSquared) + FMath::Sqrt(Out.DistanceSquared);
			BestFirst.Add(Crossing);
		}
		BestFirst.StableSort([](const FCrowdLaneCrossing& A, const FCrowdLaneCrossing& B) { return A.PathDistance < B.PathDistance; });
		return BestFirst;
	}

	bool FindCrossingsInZone(TConstArrayView<FVector> Samples, TConstArrayView<FVector> CentreLine, float Width,
		const FZoneGraphStorage& Storage, TArray<FCrowdLaneCrossing>& OutBestFirst) {
		OutBestFirst.Reset();
		FCrowdZoneRun Run;
		if (!FindZoneRun(Samples, CentreLine, Width, Run)) return false;
		OutBestFirst = LanesForRun(Run, Storage);
		return !OutBestFirst.IsEmpty();
	}

	bool IsInZone(TConstArrayView<FVector> CentreLine, float Width, const FVector& Point, FVector* OutTangent) {
		if (CentreLine.Num() < 2) return false;
		const FLinePoint OnLine{ NearestOnLine(CentreLine, Point) };
		// Past an end, the nearest point is that end. Along is measured in 2D, so the length is too (a sloped line is
		// shorter seen from above)
		double LineLength2D{};
		for (int32 i{ 1 }; i < CentreLine.Num(); ++i) LineLength2D += FVector::Dist2D(CentreLine[i - 1], CentreLine[i]);
		if (OnLine.Along <= 0. || OnLine.Along >= LineLength2D) return false;
		if (OnLine.DistanceSquared > FMath::Square(Width * 0.5) || FMath::Abs(OnLine.Location.Z - Point.Z) > ZoneFloorHeight) return false;
		if (OutTangent) *OutTangent = (CentreLine[OnLine.Segment + 1] - CentreLine[OnLine.Segment]).GetSafeNormal();
		return true;
	}

	double DepthInZone(TConstArrayView<FVector> CentreLine, const FVector& Point, int32 Direction) {
		const double Along{ NearestOnLine(CentreLine, Point).Along };
		if (Direction >= 0) return Along;
		double LineLength2D{};
		for (int32 i{ 1 }; i < CentreLine.Num(); ++i) LineLength2D += FVector::Dist2D(CentreLine[i - 1], CentreLine[i]);
		return LineLength2D - Along;
	}

	double LaneCost(const FCrowdLaneCrossing& Crossing, int32 Load, const FCrowdLanePreference& Preference) {
		return Crossing.PathDistance + double(Preference.DetourPerAgent) * Load;
	}

	void SortByCost(TArray<FCrowdLaneCrossing>& InOutCrossings, TFunctionRef<int32(const FCrowdLaneCrossing&)> LoadOf,
		const FCrowdLanePreference& Preference) {
		TArray<TPair<double, FCrowdLaneCrossing>> Costed;
		for (const FCrowdLaneCrossing& Crossing : InOutCrossings) Costed.Emplace(LaneCost(Crossing, LoadOf(Crossing), Preference), Crossing);
		Costed.StableSort([](const TPair<double, FCrowdLaneCrossing>& A, const TPair<double, FCrowdLaneCrossing>& B) { return A.Key < B.Key; });
		InOutCrossings.Reset();
		for (const TPair<double, FCrowdLaneCrossing>& Entry : Costed) InOutCrossings.Add(Entry.Value);
	}

	double ClaimSeconds(double WalkBefore, double ToLane, double Stretch, float Speed) {
		return (WalkBefore + ToLane + Stretch) / FMath::Max(Speed, MinClaimSpeed);
	}

	double Length(TConstArrayView<FVector> Points) {
		double Total{};
		for (int32 i{ 1 }; i < Points.Num(); ++i) Total += FVector::Dist(Points[i - 1], Points[i]);
		return Total;
	}

	TArray<FVector> StretchPoints(const FZoneGraphStorage& Storage, const FCrowdLaneCrossing& Crossing) {
		TArray<FVector> Points;
		if (!Storage.Lanes.IsValidIndex(Crossing.LaneIndex)) return Points;
		const FZoneLaneData& Lane{ Storage.Lanes[Crossing.LaneIndex] };
		Points.Add(Crossing.Entry);
		for (int32 Segment{ Crossing.EntrySegment + 1 }; Segment <= Crossing.ExitSegment; ++Segment) Points.Add(Storage.LanePoints[Lane.PointsBegin + Segment]);
		Points.Add(Crossing.Exit);
		return Points;
	}

	void AppendLaneStretch(const FZoneGraphStorage& Storage, const FCrowdLaneCrossing& Crossing, FNavCorridor& InOutCorridor) {
		if (!Storage.Lanes.IsValidIndex(Crossing.LaneIndex)) return;
		const FZoneLaneData& Lane{ Storage.Lanes[Crossing.LaneIndex] };
		const double HalfWidth{ Lane.Width * 0.5 };
		// Right of the lane's direction along a segment (Y is right of X, Z up)
		const auto SegmentRight = [&](int32 Segment) {
			const int32 Point{ Lane.PointsBegin + Segment };
			const FVector Along{ (Storage.LanePoints[Point + 1] - Storage.LanePoints[Point]).GetSafeNormal() };
			return FVector::CrossProduct(Storage.LaneUpVectors[Point], Along).GetSafeNormal();
		};

		TArray<FNavCorridorPortal> Portals;
		Portals.Add(LanePortal(Crossing.Entry, SegmentRight(Crossing.EntrySegment), HalfWidth, true));
		// The lane's own points between where it's joined and left
		for (int32 Segment{ Crossing.EntrySegment + 1 }; Segment <= Crossing.ExitSegment; ++Segment) {
			const int32 Point{ Lane.PointsBegin + Segment };
			const FVector Right{ FVector::CrossProduct(Storage.LaneUpVectors[Point], Storage.LaneTangentVectors[Point]).GetSafeNormal() };
			Portals.Add(LanePortal(Storage.LanePoints[Point], Right, HalfWidth, false));
		}
		Portals.Add(LanePortal(Crossing.Exit, SegmentRight(Crossing.ExitSegment), HalfWidth, true));
		AppendPortals(Portals, InOutCorridor);
	}

	void AppendPortals(TConstArrayView<FNavCorridorPortal> Portals, FNavCorridor& InOutCorridor) {
		for (const FNavCorridorPortal& Portal : Portals) {
			// In 2D: the navmesh sits a little above the floor the lanes are at
			if (!InOutCorridor.Portals.IsEmpty() && FVector::Dist2D(InOutCorridor.Portals.Last().Location, Portal.Location) < SamePortalDistance) continue;
			InOutCorridor.Portals.Add(Portal);
		}
	}

	bool MakeLaneCorridor(const FZoneGraphStorage& Storage, int32 LaneIndex, FNavCorridor& OutCorridor) {
		OutCorridor.Reset();
		if (!Storage.Lanes.IsValidIndex(LaneIndex) || Storage.Lanes[LaneIndex].GetNumPoints() < 2) return false;
		const FZoneLaneData& Lane{ Storage.Lanes[LaneIndex] };
		FCrowdLaneCrossing Whole;
		Whole.LaneIndex = LaneIndex;
		Whole.EntrySegment = 0;
		Whole.Entry = Storage.LanePoints[Lane.PointsBegin];
		Whole.ExitSegment = Lane.GetNumPoints() - 2;
		Whole.Exit = Storage.LanePoints[Lane.PointsEnd - 1];
		AppendLaneStretch(Storage, Whole, OutCorridor);
		return true;
	}
}
