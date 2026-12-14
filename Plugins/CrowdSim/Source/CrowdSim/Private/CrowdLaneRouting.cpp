#include "CrowdLaneRouting.h"
#include "NavCorridor.h"
#include "ZoneGraphTypes.h"
#include "Algo/BinarySearch.h"

namespace CrowdLaneRouting {
	namespace {
		// Path points are looked at this far apart (cm) to find where a path is inside a zone: fine enough for any lane
		// stretch worth taking (MinLaneStretch is several of them)
		constexpr double PathSampleStep{ 25. };

		// A route's corridors are joined where they meet: a portal this close (cm, 2D) to the last is the same one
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

		// A line's length seen from above (cm): what NearestOnLine's Along is measured against (a sloped line is shorter so)
		double Length2D(TConstArrayView<FVector> Line) {
			double Total{};
			for (int32 i{ 1 }; i < Line.Num(); ++i) Total += FVector::Dist2D(Line[i - 1], Line[i]);
			return Total;
		}

		// Right of a lane's direction along one of its segments (Y is right of X, Z up)
		FVector SegmentRight(const FZoneGraphStorage& Storage, const FZoneLaneData& Lane, int32 Segment) {
			const int32 Point{ Lane.PointsBegin + Segment };
			const FVector Along{ (Storage.LanePoints[Point + 1] - Storage.LanePoints[Point]).GetSafeNormal() };
			return FVector::CrossProduct(Storage.LaneUpVectors[Point], Along).GetSafeNormal();
		}

		// The mouth a zone is gone into by going Direction along its line: its end there, the way in (2D) and its right
		bool MouthFrame(TConstArrayView<FVector> CentreLine, int32 Direction, FVector& OutEnd, FVector& OutInto, FVector& OutRight) {
			if (CentreLine.Num() < 2) return false;
			const bool bFromStart{ Direction >= 0 };
			OutEnd = bFromStart ? CentreLine[0] : CentreLine.Last();
			const FVector Next{ bFromStart ? CentreLine[1] : CentreLine[CentreLine.Num() - 2] };
			OutInto = (Next - OutEnd).GetSafeNormal2D();
			OutRight = FVector::CrossProduct(FVector::UpVector, OutInto);
			return true;
		}

		// A point of a lane stretch: where, the lane's right there, how far along the stretch (cm), a corner of the route
		struct FStretchPoint {
			FVector Location;
			FVector Right;
			double Along;
			bool bCorner;
		};

		// Points where a funnel has narrowed to the lane and starts widening again (a straight lane has none of its own)
		void InsertMergePoints(TArray<FStretchPoint>& Points, double Merge) {
			const double Total{ Points.Last().Along };
			for (const double Along : { Merge, Total - Merge }) {
				const int32 After{ int32(Algo::LowerBoundBy(Points, Along, &FStretchPoint::Along)) };
				if (!Points.IsValidIndex(After) || After == 0 || FMath::IsNearlyEqual(Points[After].Along, Along, 1.)) continue;
				const FStretchPoint& Before{ Points[After - 1] };
				const double T{ (Along - Before.Along) / FMath::Max(Points[After].Along - Before.Along, UE_SMALL_NUMBER) };
				Points.Insert({ FMath::Lerp(Before.Location, Points[After].Location, T), Before.Right, Along, false }, After);
			}
		}

		// The portal at a stretch point: its Location on the lane, moved across towards the zone's ends to where the agent
		// walks in or out (FCrowdLaneFunnel's offsets, along Right), which is the path the agent follows. Its sides are the
		// zone's room there (from the entry's to the exit's, never narrower than the lane): they're only the walls avoidance
		// keeps the agent off (UMassNavMeshNavigationBoundaryProcessor). The lane's own edges, closer than an agent's radius,
		// had avoidance brake every agent in a lane
		FNavCorridorPortal FunnelPortal(const FStretchPoint& Point, const FCrowdLaneFunnel& Funnel, double HalfWidth, double Total, double Merge) {
			const bool bEntryHalf{ Point.Along <= Total * 0.5 };
			const FCrowdLaneFunnel::FEnd& End{ bEntryHalf ? Funnel.Entry : Funnel.Exit };
			const double FromEnd{ bEntryHalf ? Point.Along : Total - Point.Along };
			// 1 at the zone's end, 0 once narrowed to the lane
			const double Open{ Merge > 0. ? 1. - FMath::Clamp(FromEnd / Merge, 0., 1.) : 0. };
			const double T{ Total > 0. ? FMath::Clamp(Point.Along / Total, 0., 1.) : 0. };
			const double RoomLeft{ FMath::Min(FMath::Lerp(Funnel.Entry.Left, Funnel.Exit.Left, T), -HalfWidth) };
			const double RoomRight{ FMath::Max(FMath::Lerp(Funnel.Entry.Right, Funnel.Exit.Right, T), HalfWidth) };
			// Inside the portal's sides wherever it is
			const double Across{ FMath::Clamp(End.Across, RoomLeft, RoomRight) * Open };
			FNavCorridorPortal Portal;
			Portal.Location = Point.Location + Point.Right * Across;
			Portal.Left = Point.Location + Point.Right * RoomLeft;
			Portal.Right = Point.Location + Point.Right * RoomRight;
			Portal.bIsPathCorner = Point.bCorner;
			return Portal;
		}
	}

	// ---- Paths and zones ----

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

	double Length(TConstArrayView<FVector> Points) {
		double Total{};
		for (int32 i{ 1 }; i < Points.Num(); ++i) Total += FVector::Dist(Points[i - 1], Points[i]);
		return Total;
	}

	bool FindZoneRun(TConstArrayView<FVector> Samples, TConstArrayView<FVector> CentreLine, float Width, double MinStretch,
		double FloorTolerance, FCrowdZoneRun& OutRun) {
		OutRun = {};
		if (CentreLine.Num() < 2) return false;

		// The first stretch of the path inside the zone (IsInZone: between its ends, within half its width of its line, on its
		// floor) that goes MinStretch along its line. Measured along the line, not along the path: a path cutting across the
		// corner of a narrow zone's mouth (a gantry's, out past its walls, on its way into the gantry beside it) is longer in
		// it than it goes along it, and isn't running along it
		const auto Along = [&](int32 Sample) { return NearestOnLine(CentreLine, Samples[Sample]).Along; };
		const auto LongEnough = [&](int32 From, int32 To) { return FMath::Abs(Along(To) - Along(From)) >= MinStretch; };
		int32 First{ INDEX_NONE }, Last{ INDEX_NONE };
		for (int32 i{}; i < Samples.Num(); ++i) {
			if (IsInZone(CentreLine, Width, Samples[i], FloorTolerance)) {
				if (First == INDEX_NONE) First = i;
				Last = i;
			}
			else if (First != INDEX_NONE) {
				if (LongEnough(First, Last)) break;
				// Crossing it, not along it: look for a later stretch
				First = Last = INDEX_NONE;
			}
		}
		if (First == INDEX_NONE || !LongEnough(First, Last)) return false;
		OutRun.PathIn = Samples[First];
		OutRun.PathOut = Samples[Last];
		OutRun.Direction = NearestOnLine(CentreLine, OutRun.PathOut).Along >= NearestOnLine(CentreLine, OutRun.PathIn).Along ? 1 : -1;
		return true;
	}

	bool IsInZone(TConstArrayView<FVector> CentreLine, float Width, const FVector& Point, double FloorTolerance) {
		if (CentreLine.Num() < 2) return false;
		const FLinePoint OnLine{ NearestOnLine(CentreLine, Point) };
		// Past an end, the nearest point is that end
		if (OnLine.Along <= 0. || OnLine.Along >= Length2D(CentreLine)) return false;
		return OnLine.DistanceSquared <= FMath::Square(Width * 0.5)
			&& FMath::Abs(OnLine.Location.Z - Point.Z) <= FloorTolerance;
	}

	bool IsPolygonInZone(TConstArrayView<FVector> Corners, const FVector& Centre, TConstArrayView<FVector> CentreLine, float Width, double FloorTolerance) {
		if (CentreLine.Num() < 2) return false;
		if (IsInZone(CentreLine, Width, Centre, FloorTolerance)) return true;
		if (Corners.Num() < 3) return false;
		// A passage's polygon is small: a big one (a concourse the zone's line crosses) is not in the zone for that
		constexpr double PassagePolygonReach{ 500. };
		const double Total{ Length2D(CentreLine) };
		for (const double Share : { 0.5, 0.25, 0.75 }) {
			// The point that far along the line
			double Left{ Total * Share };
			FVector OnLine{ CentreLine.Last() };
			for (int32 i{ 1 }; i < CentreLine.Num(); ++i) {
				const double Segment{ FVector::Dist2D(CentreLine[i - 1], CentreLine[i]) };
				if (Left <= Segment || i == CentreLine.Num() - 1) {
					OnLine = FMath::Lerp(CentreLine[i - 1], CentreLine[i], Segment > UE_SMALL_NUMBER ? FMath::Clamp(Left / Segment, 0., 1.) : 0.);
					break;
				}
				Left -= Segment;
			}
			// Inside the outline: on the same side of every edge (either winding)
			bool bPositive{ false }, bNegative{ false };
			for (int32 i{}; i < Corners.Num(); ++i) {
				const FVector2D Edge{ FVector2D(Corners[(i + 1) % Corners.Num()] - Corners[i]) };
				const double Cross{ FVector2D::CrossProduct(Edge, FVector2D(OnLine - Corners[i])) };
				bPositive |= Cross > 0.;
				bNegative |= Cross < 0.;
			}
			if (bPositive && bNegative || FMath::Abs(Centre.Z - OnLine.Z) > FloorTolerance) continue;
			bool bSmall{ true };
			for (const FVector& Corner : Corners) bSmall &= FVector::Dist2D(Corner, OnLine) <= PassagePolygonReach;
			if (bSmall) return true;
		}
		return false;
	}

	namespace {
		// A part of something inside a zone is more than this (cm) each way: a polygon only meeting the zone's side has none
		constexpr double MinInZoneCm{ 1. };

		// One segment of a zone's line: where it starts along the line (cm), its frame (along it, across it to the left) and length
		struct FZoneSegment {
			FVector2D From;
			FVector2D Along;
			FVector2D Across;
			double Length{};
			double Start{};
			double FromZ{}, ToZ{};

			double LineZ(double U) const { return FMath::Lerp(FromZ, ToZ, Length > 0. ? FMath::Clamp(U / Length, 0., 1.) : 0.); }
			// A point in the segment's frame: X along it from its start, Y across it, Z as it is
			FVector Local(const FVector& Point) const {
				const FVector2D Offset{ FVector2D(Point) - From };
				return FVector(FVector2D::DotProduct(Offset, Along), FVector2D::DotProduct(Offset, Across), Point.Z);
			}
		};

		// Calls Visit(Segment) for each segment of the line that has a length
		template <class FVisit> void ForEachZoneSegment(TConstArrayView<FVector> CentreLine, FVisit&& Visit) {
			double Start{};
			for (int32 i{ 1 }; i < CentreLine.Num(); ++i) {
				const FVector2D Segment{ FVector2D(CentreLine[i]) - FVector2D(CentreLine[i - 1]) };
				const double Length{ Segment.Size() };
				if (Length > UE_SMALL_NUMBER) {
					const FVector2D Along{ Segment / Length };
					Visit(FZoneSegment{ FVector2D(CentreLine[i - 1]), Along, FVector2D(-Along.Y, Along.X), Length, Start, CentreLine[i - 1].Z, CentreLine[i].Z });
				}
				Start += Length;
			}
		}

		// How deep (cm from the zone's nearer end, at most half its length) something inside it reaches, from the stretch of its line, From to To
		// cm along it, it spans
		double DepthOfSpan(double From, double To, double LineLength) {
			const double Middle{ LineLength * 0.5 };
			if (To < Middle) return FMath::Max(To, 0.);
			if (From > Middle) return FMath::Max(LineLength - From, 0.);
			return Middle;
		}
	}

	FPolygonInZone MeasurePolygonInZone(TConstArrayView<FVector> Corners, TConstArrayView<FVector> CentreLine, float Width, double FloorTolerance) {
		FPolygonInZone Out;
		if (Corners.Num() < 3) return Out;
		const double HalfWidth{ Width * 0.5 };
		double SpanFrom{ TNumericLimits<double>::Max() }, SpanTo{ TNumericLimits<double>::Lowest() };
		ForEachZoneSegment(CentreLine, [&](const FZoneSegment& Segment) {
			// The polygon in the segment's frame, clipped to its box (Sutherland-Hodgman, heights carried along)
			TArray<FVector, TInlineAllocator<12>> Clipped;
			double AcrossMin{ TNumericLimits<double>::Max() }, AcrossMax{ TNumericLimits<double>::Lowest() };
			for (const FVector& Corner : Corners) {
				Clipped.Add(Segment.Local(Corner));
				AcrossMin = FMath::Min(AcrossMin, Clipped.Last().Y);
				AcrossMax = FMath::Max(AcrossMax, Clipped.Last().Y);
			}
			const auto ClipTo = [&](int32 Axis, double Limit, double Sign) {
				// Keeps the part where Sign * (Point[Axis] - Limit) <= 0
				TArray<FVector, TInlineAllocator<12>> Kept;
				for (int32 i{}; i < Clipped.Num(); ++i) {
					const FVector& P{ Clipped[i] };
					const FVector& Q{ Clipped[(i + 1) % Clipped.Num()] };
					const double DP{ Sign * (P[Axis] - Limit) }, DQ{ Sign * (Q[Axis] - Limit) };
					if (DP <= 0.) Kept.Add(P);
					if ((DP < 0.) != (DQ < 0.) && DP != DQ) Kept.Add(FMath::Lerp(P, Q, DP / (DP - DQ)));
				}
				Clipped = MoveTemp(Kept);
			};
			ClipTo(0, 0., -1.);
			ClipTo(0, Segment.Length, 1.);
			ClipTo(1, -HalfWidth, -1.);
			ClipTo(1, HalfWidth, 1.);
			if (Clipped.Num() < 3) return;
			FBox Box(ForceInit);
			for (const FVector& Point : Clipped) Box += Point;
			if (Box.Max.X - Box.Min.X <= MinInZoneCm || Box.Max.Y - Box.Min.Y <= MinInZoneCm) return;
			// On the zone's floor there: the inside part's middle against the line's height at it
			const FVector Middle{ Box.GetCenter() };
			if (FMath::Abs(Middle.Z - Segment.LineZ(Middle.X)) > FloorTolerance) return;
			Out.bOverlaps = true;
			Out.AcrossCm = FMath::Max(Out.AcrossCm, AcrossMax - AcrossMin);
			SpanFrom = FMath::Min(SpanFrom, Segment.Start + Box.Min.X);
			SpanTo = FMath::Max(SpanTo, Segment.Start + Box.Max.X);
		});
		if (Out.bOverlaps) Out.DepthCm = DepthOfSpan(SpanFrom, SpanTo, Length2D(CentreLine));
		return Out;
	}

	FStepInZone MeasureStepInZone(TConstArrayView<FVector> CentreLine, float Width, const FVector& A, const FVector& B, double FloorTolerance) {
		FStepInZone Out;
		const double HalfWidth{ Width * 0.5 };
		const double StepLength{ FVector::Dist2D(A, B) };
		if (StepLength <= UE_SMALL_NUMBER) return Out;
		double SpanFrom{ TNumericLimits<double>::Max() }, SpanTo{ TNumericLimits<double>::Lowest() };
		ForEachZoneSegment(CentreLine, [&](const FZoneSegment& Segment) {
			// The step in the segment's frame, clipped to its box (Liang-Barsky): the part of it, T0 to T1 of the way from A to B, inside
			const FVector Start{ Segment.Local(A) }, End{ Segment.Local(B) };
			const double DU{ End.X - Start.X }, DV{ End.Y - Start.Y };
			double T0{ 0. }, T1{ 1. };
			const auto Clip = [&](double P, double Q) {
				// Keeps the part where P * T <= Q
				if (FMath::Abs(P) <= UE_SMALL_NUMBER) return Q >= 0.;
				const double T{ Q / P };
				if (P < 0.) T0 = FMath::Max(T0, T);
				else T1 = FMath::Min(T1, T);
				return T0 < T1;
			};
			if (!Clip(-DU, Start.X) || !Clip(DU, Segment.Length - Start.X) || !Clip(-DV, Start.Y + HalfWidth) || !Clip(DV, HalfWidth - Start.Y)) return;
			// On the zone's floor there (an escalator's line climbs: its height where the inside part's middle is along it)
			const double TMiddle{ (T0 + T1) * 0.5 };
			if (FMath::Abs(FMath::Lerp(A.Z, B.Z, TMiddle) - Segment.LineZ(Start.X + DU * TMiddle)) > FloorTolerance) return;
			Out.AlongCm += DU * (T1 - T0);
			Out.InsideCm += StepLength * (T1 - T0);
			const double U0{ Segment.Start + Start.X + DU * T0 }, U1{ Segment.Start + Start.X + DU * T1 };
			SpanFrom = FMath::Min(SpanFrom, FMath::Min(U0, U1));
			SpanTo = FMath::Max(SpanTo, FMath::Max(U0, U1));
		});
		if (Out.InsideCm > 0.) Out.DepthCm = DepthOfSpan(SpanFrom, SpanTo, Length2D(CentreLine));
		return Out;
	}

	double ThroughDepthCm(TConstArrayView<FVector> CentreLine) {
		return FMath::Min(ThroughDepthShare * Length2D(CentreLine), MaxGrazeCm);
	}

	bool IsAtZone(TConstArrayView<FVector> CentreLine, float Width, const FVector& Point, double NearEnd, double FloorTolerance) {
		if (CentreLine.Num() < 2) return false;
		const double Reach{ Width * 0.5 + NearEnd };
		return IsInZone(CentreLine, Width, Point, FloorTolerance) || FVector::Dist2D(Point, CentreLine[0]) < Reach || FVector::Dist2D(Point, CentreLine.Last()) < Reach;
	}

	double DepthInZone(TConstArrayView<FVector> CentreLine, const FVector& Point, int32 Direction) {
		const double Along{ NearestOnLine(CentreLine, Point).Along };
		return Direction >= 0 ? Along : Length2D(CentreLine) - Along;
	}

	// ---- Lanes ----

	TArray<FCrowdLaneCrossing> LanesForRun(const FCrowdZoneRun& Run, const FZoneGraphStorage& Storage, double MinStretch) {
		// The lanes that run from where the path comes in to where it goes out (its way), nearest to it at both ends first.
		// Measured between the path's nearest points on the lane, which can be shorter than the run: half will do
		const double MinLaneStretch{ MinStretch * 0.5 };
		TArray<FCrowdLaneCrossing> BestFirst;
		for (int32 LaneIndex{}; LaneIndex < Storage.Lanes.Num(); ++LaneIndex) {
			const FZoneLaneData& Lane{ Storage.Lanes[LaneIndex] };
			if (Lane.GetNumPoints() < 2) continue;
			const TConstArrayView<FVector> LanePoints{ MakeArrayView(Storage.LanePoints.GetData() + Lane.PointsBegin, Lane.GetNumPoints()) };
			const FLinePoint In{ NearestOnLine(LanePoints, Run.PathIn) };
			const FLinePoint Out{ NearestOnLine(LanePoints, Run.PathOut) };
			if (Out.Along - In.Along < MinLaneStretch) continue;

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

	bool NearestLaneDirection(const FZoneGraphStorage& Storage, const FVector& Point, FVector& OutDirection, double* OutMargin,
		double* OutLaneWidth, int32* OutLaneIndex) {
		// Each lane's distance, way at Point (lane points run the way the lane goes), width and index
		struct FNearLane {
			double Distance{};
			FVector Direction{ FVector::ZeroVector };
			double Width{};
			int32 Index{};
		};
		TArray<FNearLane, TInlineAllocator<8>> Lanes;
		for (int32 LaneIndex{}; LaneIndex < Storage.Lanes.Num(); ++LaneIndex) {
			const FZoneLaneData& Lane{ Storage.Lanes[LaneIndex] };
			if (Lane.GetNumPoints() < 2) continue;
			const TConstArrayView<FVector> Points{ MakeArrayView(Storage.LanePoints.GetData() + Lane.PointsBegin, Lane.GetNumPoints()) };
			const FLinePoint OnLane{ NearestOnLine(Points, Point) };
			Lanes.Add({ FMath::Sqrt(OnLane.DistanceSquared), (Points[OnLane.Segment + 1] - Points[OnLane.Segment]).GetSafeNormal(), double(Lane.Width), LaneIndex });
		}
		if (Lanes.IsEmpty()) return false;
		const FNearLane* Nearest{ &Lanes[0] };
		for (const FNearLane& Lane : Lanes) if (Lane.Distance < Nearest->Distance) Nearest = &Lane;
		OutDirection = Nearest->Direction;
		if (OutLaneWidth) *OutLaneWidth = Nearest->Width;
		if (OutLaneIndex) *OutLaneIndex = Nearest->Index;
		if (OutMargin) {
			*OutMargin = TNumericLimits<double>::Max();
			for (const FNearLane& Lane : Lanes) {
				if (FVector::DotProduct(Lane.Direction, Nearest->Direction) < 0.) *OutMargin = FMath::Min(*OutMargin, Lane.Distance - Nearest->Distance);
			}
		}
		return true;
	}

	TArray<bool> StandingLanes(const FZoneGraphStorage& Storage, TConstArrayView<FVector> CentreLine) {
		TArray<bool> Standing;
		Standing.Init(false, Storage.Lanes.Num());
		if (CentreLine.Num() < 2) return Standing;
		const FVector LineWay{ (CentreLine.Last() - CentreLine[0]).GetSafeNormal2D() };
		// Each lane's way along the line, and how far left of its own way it lies from the line (at its middle)
		struct FSide {
			int32 Index{};
			int32 Way{};
			double Left{};
		};
		TArray<FSide, TInlineAllocator<8>> Sides;
		for (int32 LaneIndex{}; LaneIndex < Storage.Lanes.Num(); ++LaneIndex) {
			const FZoneLaneData& Lane{ Storage.Lanes[LaneIndex] };
			if (Lane.GetNumPoints() < 2) continue;
			const FVector First{ Storage.LanePoints[Lane.PointsBegin] };
			const FVector Last{ Storage.LanePoints[Lane.PointsEnd - 1] };
			const FVector Way{ (Last - First).GetSafeNormal2D() };
			const FVector Middle{ (First + Last) * 0.5 };
			const FVector Offset{ (Middle - NearestOnLine(CentreLine, Middle).Location) * FVector(1., 1., 0.) };
			// Left of the way it goes (Y is right of X)
			const FVector LeftOfWay{ Way.Y, -Way.X, 0. };
			Sides.Add({ LaneIndex, FVector::DotProduct(Way, LineWay) >= 0. ? 1 : -1, FVector::DotProduct(Offset, LeftOfWay) });
		}
		for (const int32 Way : { 1, -1 }) {
			TArray<FSide, TInlineAllocator<8>> OneWay;
			for (const FSide& Side : Sides) if (Side.Way == Way) OneWay.Add(Side);
			OneWay.Sort([](const FSide& A, const FSide& B) { return A.Left > B.Left; });
			for (int32 i{}; i < (OneWay.Num() + 1) / 2; ++i) Standing[OneWay[i].Index] = true;
		}
		return Standing;
	}

	bool LaneDirectionAt(const FZoneGraphStorage& Storage, int32 LaneIndex, const FVector& Point, FVector& OutDirection, FVector* OutNearest) {
		if (!Storage.Lanes.IsValidIndex(LaneIndex)) return false;
		const FZoneLaneData& Lane{ Storage.Lanes[LaneIndex] };
		if (Lane.GetNumPoints() < 2) return false;
		const TConstArrayView<FVector> Points{ MakeArrayView(Storage.LanePoints.GetData() + Lane.PointsBegin, Lane.GetNumPoints()) };
		const FLinePoint OnLane{ NearestOnLine(Points, Point) };
		OutDirection = (Points[OnLane.Segment + 1] - Points[OnLane.Segment]).GetSafeNormal();
		if (OutNearest) *OutNearest = OnLane.Location;
		return true;
	}

	FVector LaneKeepStep(const FVector& OffsetFromLane, const FVector& BeltWay, double Band, double Speed, double DeltaTime) {
		const FVector Across{ FVector::CrossProduct(BeltWay.GetSafeNormal2D(), FVector::UpVector) };
		const double Off{ FVector::DotProduct(OffsetFromLane, Across) };
		const double Excess{ FMath::Abs(Off) - Band };
		if (Excess <= 0.) return FVector::ZeroVector;
		return -Across * FMath::Sign(Off) * FMath::Min(Excess, Speed * DeltaTime);
	}

	FVector WithoutAcross(const FVector& Velocity, const FVector& BeltWay) {
		const FVector Across{ FVector::CrossProduct(BeltWay.GetSafeNormal2D(), FVector::UpVector) };
		return Velocity - Across * FVector::DotProduct(Velocity, Across);
	}

	int32 LaneWayAlong(const FZoneGraphStorage& Storage, int32 LaneIndex, TConstArrayView<FVector> CentreLine) {
		if (!Storage.Lanes.IsValidIndex(LaneIndex) || CentreLine.Num() < 2) return 0;
		const FZoneLaneData& Lane{ Storage.Lanes[LaneIndex] };
		if (Lane.GetNumPoints() < 2) return 0;
		const FVector LaneWay{ Storage.LanePoints[Lane.PointsEnd - 1] - Storage.LanePoints[Lane.PointsBegin] };
		return FVector::DotProduct(LaneWay, CentreLine.Last() - CentreLine[0]) >= 0. ? 1 : -1;
	}

	bool OffsetFromMouth(TConstArrayView<FVector> CentreLine, int32 Direction, const FVector& Point, double FloorTolerance, FCrowdMouthOffset& OutOffset) {
		if (CentreLine.Num() < 2) return false;
		const int32 Last{ CentreLine.Num() - 1 };
		const FVector& Mouth{ Direction >= 0 ? CentreLine[0] : CentreLine[Last] };
		const FVector& Next{ Direction >= 0 ? CentreLine[1] : CentreLine[Last - 1] };
		const FVector Inward{ (Next - Mouth).GetSafeNormal2D() };
		if (Inward.IsNearlyZero() || FMath::Abs(Point.Z - Mouth.Z) > FloorTolerance) return false;
		const FVector Offset{ Point.X - Mouth.X, Point.Y - Mouth.Y, 0. };
		OutOffset.Along = FVector::DotProduct(Offset, Inward);
		OutOffset.Beside = FMath::Abs(FVector::CrossProduct(Inward, Offset).Z);
		OutOffset.Inward = Inward;
		OutOffset.Mouth = Mouth;
		return true;
	}

	bool FindBankMouth(TConstArrayView<FVector> CentreLine, const FVector& Inward, const FVector& HereMouth, const FVector& Location,
		double MinAlignment, double Reach, double MaxStagger, double FloorTolerance, int32& OutWay, FVector& OutMouth) {
		if (CentreLine.Num() < 2) return false;
		const double Alignment{ FVector::DotProduct((CentreLine.Last() - CentreLine[0]).GetSafeNormal2D(), Inward) };
		if (FMath::Abs(Alignment) < MinAlignment) return false;
		OutWay = Alignment > 0. ? 1 : -1;
		OutMouth = OutWay > 0 ? CentreLine[0] : CentreLine.Last();
		const double Stagger{ FVector::DotProduct(FVector(OutMouth.X - HereMouth.X, OutMouth.Y - HereMouth.Y, 0.), Inward) };
		return FMath::Abs(Stagger) <= MaxStagger && FVector::Dist2D(Location, OutMouth) <= Reach
			&& FMath::Abs(OutMouth.Z - Location.Z) <= FloorTolerance;
	}

	FVector StretchRight(const FZoneGraphStorage& Storage, const FCrowdLaneCrossing& Crossing, bool bAtExit) {
		if (!Storage.Lanes.IsValidIndex(Crossing.LaneIndex)) return FVector::RightVector;
		return SegmentRight(Storage, Storage.Lanes[Crossing.LaneIndex], bAtExit ? Crossing.ExitSegment : Crossing.EntrySegment);
	}

	// ---- Choosing a lane ----

	double LaneCost(const FCrowdLaneCrossing& Crossing, int32 Load, const FCrowdLanePreference& Preference, const FCrowdLaneChoiceTuning& Tuning) {
		return Crossing.PathDistance + double(Preference.DetourOr(Tuning.DetourPerAgent)) * Load;
	}

	void SortByCost(TArray<FCrowdLaneCrossing>& InOutCrossings, TFunctionRef<int32(const FCrowdLaneCrossing&)> LoadOf,
		const FCrowdLanePreference& Preference, const FCrowdLaneChoiceTuning& Tuning) {
		TArray<TPair<double, FCrowdLaneCrossing>> Costed;
		for (const FCrowdLaneCrossing& Crossing : InOutCrossings) Costed.Emplace(LaneCost(Crossing, LoadOf(Crossing), Preference, Tuning), Crossing);
		Costed.StableSort([](const TPair<double, FCrowdLaneCrossing>& A, const TPair<double, FCrowdLaneCrossing>& B) { return A.Key < B.Key; });
		InOutCrossings.Reset();
		for (const TPair<double, FCrowdLaneCrossing>& Entry : Costed) InOutCrossings.Add(Entry.Value);
	}

	double ClaimSeconds(double WalkBefore, double ToLane, double Stretch, float Speed, float MinSpeed) {
		return (WalkBefore + ToLane + Stretch) / FMath::Max3(Speed, MinSpeed, 1.f);
	}

	// ---- Lane stretches as path corridors ----

	TArray<FNavCorridorPortal> StretchPortals(const FZoneGraphStorage& Storage, const FCrowdLaneCrossing& Crossing, const FCrowdLaneFunnel& Funnel) {
		TArray<FNavCorridorPortal> Portals;
		if (!Storage.Lanes.IsValidIndex(Crossing.LaneIndex)) return Portals;
		const FZoneLaneData& Lane{ Storage.Lanes[Crossing.LaneIndex] };
		const double HalfWidth{ Lane.Width * 0.5 };

		// The stretch's points: its entry, the lane's own points between, its exit
		TArray<FStretchPoint> Points;
		Points.Add({ Crossing.Entry, SegmentRight(Storage, Lane, Crossing.EntrySegment), 0., true });
		for (int32 Segment{ Crossing.EntrySegment + 1 }; Segment <= Crossing.ExitSegment; ++Segment) {
			const int32 Point{ Lane.PointsBegin + Segment };
			const FVector Right{ FVector::CrossProduct(Storage.LaneUpVectors[Point], Storage.LaneTangentVectors[Point]).GetSafeNormal() };
			Points.Add({ Storage.LanePoints[Point], Right, Points.Last().Along + FVector::Dist(Points.Last().Location, Storage.LanePoints[Point]), false });
		}
		Points.Add({ Crossing.Exit, SegmentRight(Storage, Lane, Crossing.ExitSegment),
			Points.Last().Along + FVector::Dist(Points.Last().Location, Crossing.Exit), true });

		const double Total{ Points.Last().Along };
		const double Merge{ FMath::Min(Funnel.MergeLength, Total * 0.5) };
		// A plain lane at both ends needs no points where it would have narrowed
		const auto Opens = [HalfWidth](const FCrowdLaneFunnel::FEnd& End) {
			return End.Left < -HalfWidth || End.Right > HalfWidth || End.Across != 0.;
		};
		if (Opens(Funnel.Entry) || Opens(Funnel.Exit)) InsertMergePoints(Points, Merge);
		for (const FStretchPoint& Point : Points) Portals.Add(FunnelPortal(Point, Funnel, HalfWidth, Total, Merge));
		return Portals;
	}

	void AppendLaneStretch(TConstArrayView<FNavCorridorPortal> Portals, FNavCorridor& InOutCorridor) {
		if (Portals.IsEmpty()) return;
		// The navmesh path to the lane ends where it's walked into, as a point: as wide as the stretch's first portal there,
		// so the walls avoidance keeps the agent in don't pinch to nothing at the mouth
		if (!InOutCorridor.Portals.IsEmpty() && FVector::Dist2D(InOutCorridor.Portals.Last().Location, Portals[0].Location) < SamePortalDistance) {
			FNavCorridorPortal& Joint{ InOutCorridor.Portals.Last() };
			const FVector Lift{ 0., 0., Joint.Location.Z - Portals[0].Location.Z };
			Joint.Left = Portals[0].Left + Lift;
			Joint.Right = Portals[0].Right + Lift;
		}
		AppendPortals(Portals, InOutCorridor);
	}

	void AppendPortals(TConstArrayView<FNavCorridorPortal> Portals, FNavCorridor& InOutCorridor) {
		for (const FNavCorridorPortal& Portal : Portals) {
			// In 2D: the navmesh sits a little above the floor the lanes are at
			if (!InOutCorridor.Portals.IsEmpty() && FVector::Dist2D(InOutCorridor.Portals.Last().Location, Portal.Location) < SamePortalDistance) continue;
			InOutCorridor.Portals.Add(Portal);
		}
	}

	void ZoneRoom(TConstArrayView<FVector> CentreLine, double UsableHalfWidth, bool bOwnSideOnly, const FVector& Point, const FVector& Right,
		double& OutLeft, double& OutRight) {
		// Where the lane is across the zone, from its line
		const FLinePoint OnLine{ NearestOnLine(CentreLine, Point) };
		const double Offset{ FVector::DotProduct(FVector(FVector2D(Point - OnLine.Location), 0.), Right) };
		OutLeft = -UsableHalfWidth - Offset;
		OutRight = UsableHalfWidth - Offset;
		// Not past the line: a lane left of it has its room up to it on its right, one right of it up to it on its left
		if (bOwnSideOnly) {
			if (Offset < 0.) OutRight = FMath::Min(OutRight, -Offset);
			else OutLeft = FMath::Max(OutLeft, -Offset);
		}
	}

	// ---- Waiting beside a zone ----

	FVector WaitingSpot(TConstArrayView<FVector> CentreLine, float Width, int32 Direction, double Setback, double Aside, int32 Side) {
		FVector End, Into, Right;
		if (!MouthFrame(CentreLine, Direction, End, Into, Right)) return FVector::ZeroVector;
		return End - Into * Setback + Right * (Side >= 0 ? 1. : -1.) * (Width * 0.5 + Aside);
	}

	double AcrossMouth(TConstArrayView<FVector> CentreLine, int32 Direction, const FVector& Point) {
		FVector End, Into, Right;
		if (!MouthFrame(CentreLine, Direction, End, Into, Right)) return 0.;
		return FVector::DotProduct(FVector(FVector2D(Point - End), 0.), Right);
	}
}

float CrowdLaneRouting::ClearanceFromStrip(const FVector& Point, TConstArrayView<FVector> Line, float Width, float FloorToleranceCm, float* OutAlongShare) {
	if (OutAlongShare) *OutAlongShare = 0.f;
	if (Line.IsEmpty()) return TNumericLimits<float>::Max();
	// Another floor: the strip is nothing to it
	double LowZ{ Line[0].Z }, HighZ{ Line[0].Z };
	for (const FVector& P : Line) {
		LowZ = FMath::Min(LowZ, P.Z);
		HighZ = FMath::Max(HighZ, P.Z);
	}
	if (Point.Z < LowZ - FloorToleranceCm || Point.Z > HighZ + FloorToleranceCm) return TNumericLimits<float>::Max();
	const FVector2D P{ Point.X, Point.Y };
	double Nearest{ FVector2D::Distance(P, FVector2D(Line[0].X, Line[0].Y)) };
	double AlongNearest{ 0. }, Travelled{ 0. };
	for (int32 i{}; i + 1 < Line.Num(); ++i) {
		const FVector2D A{ Line[i].X, Line[i].Y }, B{ Line[i + 1].X, Line[i + 1].Y };
		const FVector2D AB{ B - A };
		const double LengthSquared{ AB.SizeSquared() };
		const double T{ LengthSquared > UE_SMALL_NUMBER ? FMath::Clamp(FVector2D::DotProduct(P - A, AB) / LengthSquared, 0., 1.) : 0. };
		const double Distance{ FVector2D::Distance(P, A + AB * T) };
		if (Distance < Nearest) {
			Nearest = Distance;
			AlongNearest = Travelled + T * FMath::Sqrt(LengthSquared);
		}
		Travelled += FMath::Sqrt(LengthSquared);
	}
	if (OutAlongShare && Travelled > UE_SMALL_NUMBER) *OutAlongShare = float(AlongNearest / Travelled);
	return float(Nearest - 0.5 * double(Width));
}
