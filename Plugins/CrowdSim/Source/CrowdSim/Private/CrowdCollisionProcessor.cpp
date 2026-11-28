#include "CrowdCollisionProcessor.h"
#include "CrowdLiftRiderTag.h"
#include "CrowdAgentFragment.h"
#include "CrowdGroundProcessor.h"
#include "CrowdSettingsSubsystem.h"
#include "WaypointHandlerSubsystem.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassEntityManager.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationSubsystem.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"

namespace CrowdCollision {
	// How far (cm) an agent stopped by a wall is kept off it (straight out from the wall), so its next move starts inside
	constexpr double WallBackoff{ 0.05 };

	// A crossing this close (cm) past either end of a wall edge still counts, so a move through the corner where two
	// edges meet can't slip between them
	constexpr double EdgeEndTolerance{ 0.01 };

	// Times a move slides along a wall it hit before it just stops (a corner)
	constexpr int32 MaxSlides{ 3 };

	// Agents whose walls are fetched at most per frame (each is one or two projections and FindEdges). The rest use the
	// walls they have, or wait a frame unmoved if those don't cover them. Keeps a navmesh rebuild, after which every agent
	// in contact needs its walls again, from being one long frame
	constexpr int32 WallFetchesPerFrame{ 128 };

	// FindEdges returns at most this many edges; a fetch that fills it may have missed some, and is done again smaller
	constexpr int32 MaxEdgesPerFetch{ 64 };

	// The passes push a pair this much (cm) further than touching
	constexpr double SeparationMargin{ 0.01 };

	// Faster (cm/s) than any agent walks (DA_CrowdAgent MaxSpeed 2 m/s), for how far one can walk in a long frame. Raise it
	// if MaxSpeed or a personality's WalkSpeed is ever set higher, or the guarantee weakens on long frames
	constexpr float MaxWalkSpeed{ 300.f };

	// How much of the speed a push takes away an agent turns sideways, round what pushed it
	constexpr double SidestepShare{ 0.6 };

	// An agent pushed back by less than this (cm) in a frame keeps its velocity
	constexpr double MinPushBackForVelocity{ 0.05 };

	// Where along From→To (0..1) the move first crosses a wall, that wall, and which side of it the move starts on (+1 or
	// -1); false if it crosses none. Only a move from one side of a wall's line to the other crosses it: one starting
	// exactly on the line doesn't, so an agent left there can leave the wall inwards (UCrowdGroundProcessor puts the agents
	// it brings back just inside the edge, and stopped agents are kept WallBackoff off it)
	bool FirstWallHit(const FVector2D& From, const FVector2D& To, TConstArrayView<FCrowdWall> Walls, double& OutTime, int32& OutWall, double& OutSide) {
		const FVector2D Move{ To - From };
		OutTime = 2.;
		OutWall = INDEX_NONE;
		for (int32 i{}; i < Walls.Num(); ++i) {
			const FVector2D Edge{ Walls[i].End - Walls[i].Start };
			const double EdgeLengthSquared{ Edge.SizeSquared() };
			if (EdgeLengthSquared < UE_SMALL_NUMBER) continue;
			// Which side of the wall's line the move starts and ends on
			const double SideFrom{ FVector2D::CrossProduct(Edge, From - Walls[i].Start) };
			const double SideTo{ FVector2D::CrossProduct(Edge, To - Walls[i].Start) };
			if (SideFrom == 0. || SideFrom * SideTo >= 0.) continue;

			const double Time{ SideFrom / (SideFrom - SideTo) };
			const FVector2D Crossing{ From + Move * Time };
			const double Along{ FVector2D::DotProduct(Crossing - Walls[i].Start, Edge) / EdgeLengthSquared };
			const double Tolerance{ EdgeEndTolerance / FMath::Sqrt(EdgeLengthSquared) };
			if (Along >= -Tolerance && Along <= 1. + Tolerance && Time < OutTime) {
				OutTime = Time;
				OutWall = i;
				OutSide = SideFrom > 0. ? 1. : -1.;
			}
		}
		return OutWall != INDEX_NONE;
	}

	// Distance (cm) from Point to a wall edge
	double DistanceToWall(const FVector2D& Point, const FCrowdWall& Wall) {
		const FVector2D Edge{ Wall.End - Wall.Start };
		const double LengthSquared{ Edge.SizeSquared() };
		const double Along{ LengthSquared > UE_SMALL_NUMBER ? FMath::Clamp(FVector2D::DotProduct(Point - Wall.Start, Edge) / LengthSquared, 0., 1.) : 0. };
		return FVector2D::Distance(Point, Wall.Start + Edge * Along);
	}

	// Moves a body by Push, at most MaxTravelPerFrame from where it started the frame and never across its walls. A wall
	// in the way pins it
	void MoveBody(FCrowdBody& Body, const FVector& Push, const FCrowdCollisionLimits& Limits, TConstArrayView<FCrowdWall> Walls) {
		FVector Target{ Body.Location + FVector(Push.X, Push.Y, 0.) };
		const FVector Travel{ Target - Body.Start };
		const double TravelSquared{ Travel.SizeSquared2D() };
		if (TravelSquared > FMath::Square(Limits.MaxTravelPerFrame)) {
			Target = Body.Start + Travel.GetClampedToMaxSize2D(Limits.MaxTravelPerFrame);
			Target.Z = Body.Location.Z;
		}
		// Still within its clearance (a disc around Start none of its walls reaches into; MaxTravelPerFrame keeps every push
		// inside the circle they were fetched in, so no other wall can be there either): no wall can be in the way
		// (from where it is now, also inside it: an earlier push may have slid it out along a wall, and the disc is convex)
		else if (TravelSquared < FMath::Square(Body.WallClearance) && FVector::DistSquared2D(Body.Location, Body.Start) < FMath::Square(Body.WallClearance)) {
			Body.Location = Target;
			return;
		}
		bool bHitWall{ false };
		Body.Location = MoveInsideCrowdWalls(Body.Location, Target, Walls, bHitWall);
		if (bHitWall) Body.bPinned = true;
	}

	// How deep two bodies overlap (cm, 0 or less: apart), and the direction from B to A
	double OverlapOf(const FCrowdBody& A, const FCrowdBody& B, double MaxHeightDifference, int32 PairSeed, FVector& OutDirection) {
		if (FMath::Abs(A.Location.Z - B.Location.Z) > MaxHeightDifference) return 0.;
		FVector Apart{ A.Location - B.Location };
		Apart.Z = 0.;
		const double MinDistance{ double(A.Radius) + B.Radius };
		const double DistanceSquared{ Apart.SizeSquared() };
		if (DistanceSquared >= FMath::Square(MinDistance)) return 0.;

		// Exactly on top of each other: pick a direction that differs per pair
		const double Distance{ FMath::Sqrt(DistanceSquared) };
		OutDirection = Distance > UE_KINDA_SMALL_NUMBER ? Apart / Distance : FVector(FMath::Cos(double(PairSeed)), FMath::Sin(double(PairSeed)), 0.);
		return MinDistance - Distance;
	}

	// Fetches the navmesh wall edges around Probe into Ground (a smaller circle where one fetch can't hold them all).
	// False if there's no navmesh under Probe
	bool FetchWalls(const ARecastNavMesh& Recast, const FVector& Probe, const FCrowdCollisionLimits& Limits, float StepSearchHeight,
		int32 NavGeneration, FCrowdGroundFragment& Ground) {
		FNavLocation OnNavmesh;
		if (!Recast.ProjectPoint(Probe, OnNavmesh, FVector(1., 1., StepSearchHeight))) return false;

		TArray<FNavigationWallEdge> Edges;
		float Radius{ Limits.WallSearchRadius };
		Recast.FindEdges(OnNavmesh.NodeRef, OnNavmesh.Location, Radius, nullptr, Edges);
			// Still covering a frame's travel and walk with room to walk on: at least twice the larger
		while (Edges.Num() >= MaxEdgesPerFetch && Radius * 0.5f >= 2.f * FMath::Max(Limits.MaxTravelPerFrame, Limits.MaxWalkPerFrame)) {
			Radius *= 0.5f;
			Edges.Reset();
			Recast.FindEdges(OnNavmesh.NodeRef, OnNavmesh.Location, Radius, nullptr, Edges);
		}
		// If even the smallest circle fills a fetch, some edges may be missing: accepted (rare), and UCrowdGroundProcessor
		// brings back an agent pushed through one

		Ground.Walls.Reset(Edges.Num());
		for (const FNavigationWallEdge& Edge : Edges) {
			// Another floor's edges (connected by a ramp or stairs): its walls aren't this floor's
			const double Height{ FMath::Min(FMath::Abs(Edge.Start.Z - OnNavmesh.Location.Z), FMath::Abs(Edge.End.Z - OnNavmesh.Location.Z)) };
			if (Height <= Limits.MaxHeightDifference) Ground.Walls.Add({ FVector2D(Edge.Start), FVector2D(Edge.End) });
		}
		Ground.WallsOrigin = OnNavmesh.Location;
		Ground.WallsRadius = Radius;
		Ground.WallsNavGeneration = NavGeneration;
		return true;
	}
}

FVector MoveInsideCrowdWalls(const FVector& From, const FVector& To, TConstArrayView<FCrowdWall> Walls, bool& bOutHitWall, bool bSlide) {
	bOutHitWall = false;
	FVector2D Position{ From };
	FVector2D Target{ To };
	for (int32 Slide{}; Slide <= CrowdCollision::MaxSlides; ++Slide) {
		double Time, Side;
		int32 Wall;
		if (!CrowdCollision::FirstWallHit(Position, Target, Walls, Time, Wall, Side)) {
			Position = Target;
			break;
		}
		bOutHitWall = true;

		// Stop just before the wall, kept WallBackoff off it on the side the move came from, then carry on along it with
		// what's left of the move (none after the last slide)
		const FVector2D Crossing{ Position + (Target - Position) * Time };
		const FVector2D Along{ (Walls[Wall].End - Walls[Wall].Start).GetSafeNormal() };
		const FVector2D Inside{ FVector2D(-Along.Y, Along.X) * Side };
		FVector2D Stop{ Crossing + Inside * CrowdCollision::WallBackoff };
		// In a corner sharper than a right angle, that can be past the other wall: back off along the move instead
		double CornerTime, CornerSide;
		int32 CornerWall;
		if (CrowdCollision::FirstWallHit(Crossing, Stop, Walls, CornerTime, CornerWall, CornerSide)) {
			const FVector2D Move{ Target - Position };
			const double Length{ Move.Size() };
			Stop = Length > UE_SMALL_NUMBER ? Position + Move * FMath::Max(Time - CrowdCollision::WallBackoff / Length, 0.) : Position;
		}
		const double Rest{ FVector2D::DotProduct(Target - Crossing, Along) };
		Position = Stop;
		Target = bSlide && Slide < CrowdCollision::MaxSlides ? Stop + Along * Rest : Stop;
	}
	return FVector(Position.X, Position.Y, From.Z);
}

namespace CrowdCollision {
	// Rounds that halve the moves of agents still ending up inside another, before those are put back where they were
	constexpr int32 HalvingRounds{ 5 };

	// Rounds before those that only take away the part of each move heading into the other agent (so the two slide along
	// each other into free space instead of both stopping): a jam where the passes left some overlap still moves
	constexpr int32 SlideRounds{ 3 };

	// The guarantee: each body moves from where it was last frame (Previous) along a straight way towards where the
	// passes put it, cut at the first wall. Two bodies that weren't inside each other last frame and can meet this frame
	// may not end inside each other. Where the passes left that broken, both moves are halved, and after HalvingRounds
	// those still breaking it go back to where they were, which always keeps it. Bodies already inside each other last
	// frame (spawned so) are left to the passes, which push them apart (see UCrowdCollisionProcessor)
	void KeepApart(TArray<FCrowdBody>& Bodies, TConstArrayView<TPair<int32, int32>> Pairs, const FCrowdNeighbours& Neighbours,
		TConstArrayView<TConstArrayView<FCrowdWall>> BodyWalls, const FCrowdCollisionLimits& Limits) {
		// Bodies in no pair have nobody within reach and keep the engine's move: they're only there for the others
		TBitArray<> bMoves(false, Bodies.Num());
		for (const TPair<int32, int32>& Pair : Pairs) {
			bMoves[Pair.Key] = true;
			bMoves[Pair.Value] = true;
		}

		// Each body's way this frame: From (last frame) to To (the passes' result), and how much of it it takes
		TArray<FVector2D> From, To;
		TArray<double> Share;
		From.SetNumUninitialized(Bodies.Num());
		To.SetNumUninitialized(Bodies.Num());
		Share.Init(1., Bodies.Num());
		for (int32 i{}; i < Bodies.Num(); ++i) {
			FCrowdBody& Body{ Bodies[i] };
			To[i] = FVector2D(Body.Location);
			if (!bMoves[i]) {
				From[i] = To[i];
				continue;
			}
			From[i] = FVector2D(Body.Previous);
			// Not across a wall on the straight way (the passes went round by sliding): cut at the first one
			bool bHitWall{ false };
			To[i] = FVector2D(MoveInsideCrowdWalls(FVector(From[i].X, From[i].Y, Body.Start.Z), Body.Location, BodyWalls[i], bHitWall, false));
		}
		// A body whose last-frame position is inside a neighbour it's apart from now (a long frame) starts from where it is
		// now instead, or going back would put it inside that neighbour. Not one through a wall: that one's now is outside.
		// Until none switches (one switching can make a neighbour need to): each switches at most once, so this ends
		TBitArray<> bFromStart(false, Bodies.Num());
		for (bool bSwitched{ true }; bSwitched;) {
			bSwitched = false;
			for (int32 i{}; i < Bodies.Num(); ++i) {
				if (!bMoves[i] || Bodies[i].bImmovable || bFromStart[i]) continue;
				for (const int32 j : Neighbours.Of(i)) {
					const double Radii{ double(Bodies[i].Radius) + Bodies[j].Radius };
					if (FVector2D::DistSquared(From[i], From[j]) >= FMath::Square(Radii)) continue;
					if (FVector::DistSquared2D(Bodies[i].Start, Bodies[j].Start) < FMath::Square(Radii)) continue;
					From[i] = FVector2D(Bodies[i].Start);
					bool bHitWall{ false };
					To[i] = FVector2D(MoveInsideCrowdWalls(Bodies[i].Start, Bodies[i].Location, BodyWalls[i], bHitWall, false));
					bFromStart[i] = true;
					bSwitched = true;
					break;
				}
			}
		}
		const auto At = [&](int32 i) { return From[i] + (To[i] - From[i]) * Share[i]; };

		// How far from where it started this frame a body can end: anywhere on its way is within that of Start. Two bodies
		// further apart at the start than their radii and both of these can't end inside each other
		TArray<double> Reach;
		Reach.SetNumUninitialized(Bodies.Num());
		for (int32 i{}; i < Bodies.Num(); ++i) {
			const FVector2D Start{ Bodies[i].Start };
			Reach[i] = FMath::Max(FVector2D::Distance(From[i], Start), FVector2D::Distance(To[i], Start));
		}

		// Whether i and j end inside each other though they weren't last frame
		const auto Breaks = [&](int32 i, int32 j) {
			const double Radii{ double(Bodies[i].Radius) + Bodies[j].Radius };
			if (FVector::DistSquared2D(Bodies[i].Start, Bodies[j].Start) >= FMath::Square(Radii + Reach[i] + Reach[j])) return false;
			if (FMath::Abs(Bodies[i].Start.Z - Bodies[j].Start.Z) > Limits.MaxHeightDifference) return false;
			// Already inside each other where they start their moves: left to the passes
			if (FVector2D::DistSquared(From[i], From[j]) < FMath::Square(Radii)) return false;
			return FVector2D::DistSquared(At(i), At(j)) < FMath::Square(Radii);
		};

		// The first round checks every moving body; later ones only the bodies whose moves were just cut (and through
		// Breaks, everyone near them)
		TArray<int32> ToCheck;
		for (int32 i{}; i < Bodies.Num(); ++i) if (bMoves[i]) ToCheck.Add(i);
		TBitArray<> bCut(false, Bodies.Num());
		TArray<int32> Cut;
		for (int32 Round{}; !ToCheck.IsEmpty(); ++Round) {
			Cut.Reset();
			for (const int32 i : ToCheck) {
				for (const int32 j : Neighbours.Of(i)) {
					// The first round sees every pair from both sides: once is enough
					if ((Round == 0 && j < i && bMoves[j]) || !Breaks(i, j)) continue;
					const FVector2D Apart{ (At(i) - At(j)).GetSafeNormal() };
					// Only the ones whose move heads into the other are cut: one walking away from an agent pressing into its back
					// (the one at the front of a queue through a gap) keeps going. Neither: both (so it always ends)
					const auto Approaches = [&](int32 Body) {
						const FVector2D Towards{ Body == i ? -Apart : Apart };
						return Share[Body] > 0. && FVector2D::DotProduct((To[Body] - From[Body]) * Share[Body], Towards) > 0.;
					};
					const bool bApproachI{ Approaches(i) }, bApproachJ{ Approaches(j) };
					for (const int32 Body : { i, j }) {
						if (Share[Body] <= 0.) continue;
						if ((bApproachI || bApproachJ) && !(Body == i ? bApproachI : bApproachJ)) continue;
						// First, its move without the part heading into the other one (cut at walls again; not where that
						// would take it further from where it started the frame than the neighbour search covers)
						if (Round < SlideRounds && bMoves[Body]) {
							const FVector2D Towards{ Body == i ? -Apart : Apart };
							const FVector2D Move{ (To[Body] - From[Body]) * Share[Body] };
							const double Into{ FVector2D::DotProduct(Move, Towards) };
							const FVector2D Slid{ From[Body] + Move - Towards * FMath::Max(Into, 0.) };
							if (FVector2D::DistSquared(Slid, FVector2D(Bodies[Body].Start)) <= FMath::Square(Reach[Body])) {
								bool bHitWall{ false };
								const double Z{ Bodies[Body].Start.Z };
								To[Body] = FVector2D(MoveInsideCrowdWalls(FVector(From[Body].X, From[Body].Y, Z), FVector(Slid.X, Slid.Y, Z), BodyWalls[Body], bHitWall, false));
								Share[Body] = 1.;
							}
						}
						if (!bCut[Body]) {
							bCut[Body] = true;
							Cut.Add(Body);
						}
					}
				}
			}
			// After the sliding rounds: halved for a few rounds, then back where they were (where every pair keeps the rule):
			// this always ends
			for (const int32 Body : Cut) {
				if (Round >= SlideRounds) Share[Body] = Round < SlideRounds + HalvingRounds ? Share[Body] * 0.5 : 0.;
				bCut[Body] = false;
			}
			ToCheck = Cut;
		}

		for (int32 i{}; i < Bodies.Num(); ++i) {
			if (!bMoves[i]) continue;
			const FVector2D Final{ At(i) };
			Bodies[i].Location = FVector(Final.X, Final.Y, Bodies[i].Start.Z);
		}
	}
}

FCrowdNeighbours MakeCrowdNeighbours(int32 NumBodies, TConstArrayView<TPair<int32, int32>> Pairs) {
	FCrowdNeighbours Neighbours;
	Neighbours.Offsets.SetNumZeroed(NumBodies + 1);
	for (const TPair<int32, int32>& Pair : Pairs) {
		++Neighbours.Offsets[Pair.Key + 1];
		++Neighbours.Offsets[Pair.Value + 1];
	}
	for (int32 i{}; i < NumBodies; ++i) Neighbours.Offsets[i + 1] += Neighbours.Offsets[i];
	Neighbours.Indices.SetNumUninitialized(Neighbours.Offsets[NumBodies]);
	TArray<int32> Filled(Neighbours.Offsets);
	for (const TPair<int32, int32>& Pair : Pairs) {
		Neighbours.Indices[Filled[Pair.Key]++] = Pair.Value;
		Neighbours.Indices[Filled[Pair.Value]++] = Pair.Key;
	}
	return Neighbours;
}


double SolveCrowdCollisions(TArray<FCrowdBody>& Bodies, TConstArrayView<TPair<int32, int32>> Pairs, const FCrowdNeighbours& Neighbours,
	const FCrowdCollisionLimits& Limits) {
	for (FCrowdBody& Body : Bodies) {
		Body.Start = Body.Location;
		Body.bPinned = false;
	}

	// Only the walls each body can reach this frame (within MaxTravelPerFrame of where it starts, and the final check's way
	// from where it was last frame): pushes are tested against those, with the same result, and the nearest one sets its
	// clearance
	int32 WallCount{};
	for (const FCrowdBody& Body : Bodies) WallCount += Body.Walls.Num();
	TArray<FCrowdWall> ReachableWalls;
	ReachableWalls.Reserve(WallCount);
	TArray<TConstArrayView<FCrowdWall>> BodyWalls;
	BodyWalls.SetNum(Bodies.Num());
	for (int32 i{}; i < Bodies.Num(); ++i) {
		FCrowdBody& Body{ Bodies[i] };
		const double Reach{ Limits.MaxTravelPerFrame + FVector::Dist2D(Body.Start, Body.Previous) + CrowdCollision::WallBackoff };
		const int32 First{ ReachableWalls.Num() };
		double Nearest{ TNumericLimits<double>::Max() };
		for (const FCrowdWall& Wall : Body.Walls) {
			const double Distance{ CrowdCollision::DistanceToWall(FVector2D(Body.Start), Wall) };
			Nearest = FMath::Min(Nearest, Distance);
			if (Distance <= Reach) ReachableWalls.Add(Wall);
		}
		BodyWalls[i] = MakeArrayView(ReachableWalls.GetData() + First, ReachableWalls.Num() - First);
		Body.WallClearance = FMath::Max(Nearest - CrowdCollision::WallBackoff, 0.);
	}

	for (int32 Iteration{}; Iteration < Limits.MaxIterations; ++Iteration) {
		// Each overlapping pair is pushed apart at once, so the next pair sees where it went: a push travels down a queue
		// in one pass. Every other pass goes the other way, so neither end of the list is favoured
		double Deepest{ 0. };
		const bool bForward{ Iteration % 2 == 0 };
		for (int32 k{}; k < Pairs.Num(); ++k) {
			const TPair<int32, int32>& Pair{ Pairs[bForward ? k : Pairs.Num() - 1 - k] };
			FCrowdBody& A{ Bodies[Pair.Key] };
			FCrowdBody& B{ Bodies[Pair.Value] };
			if (A.bImmovable && B.bImmovable) continue;

			FVector Direction;
			const double Overlap{ CrowdCollision::OverlapOf(A, B, Limits.MaxHeightDifference, Pair.Key * 31 + Pair.Value, Direction) };
			if (Overlap <= 0.) continue;
			Deepest = FMath::Max(Deepest, Overlap);

			// An immovable or pinned agent doesn't move: the other one takes the whole push. Two pinned ones share it
			const bool bFixedA{ A.bPinned || A.bImmovable };
			const bool bFixedB{ B.bPinned || B.bImmovable };
			double ShareA{ 0.5 };
			if (A.bImmovable || (bFixedA && !bFixedB)) ShareA = 0.;
			else if (B.bImmovable || (bFixedB && !bFixedA)) ShareA = 1.;

			// A hair past touching, so a pair the passes separate also passes the final check (KeepApart)
			const double Push{ FMath::Min(Overlap + CrowdCollision::SeparationMargin, double(Limits.MaxPushPerIteration)) };
			if (ShareA > 0.) CrowdCollision::MoveBody(A, Direction * (Push * ShareA), Limits, BodyWalls[Pair.Key]);
			if (ShareA < 1.) CrowdCollision::MoveBody(B, -Direction * (Push * (1. - ShareA)), Limits, BodyWalls[Pair.Value]);
		}
		if (Deepest <= Limits.Tolerance) break;
	}

	for (FCrowdBody& Body : Bodies) Body.Pushed = (Body.Location - Body.Start) * FVector(1., 1., 0.);
	CrowdCollision::KeepApart(Bodies, Pairs, Neighbours, BodyWalls, Limits);

	double Deepest{ 0. };
	for (const TPair<int32, int32>& Pair : Pairs) {
		FVector Direction;
		Deepest = FMath::Max(Deepest, CrowdCollision::OverlapOf(Bodies[Pair.Key], Bodies[Pair.Value], Limits.MaxHeightDifference, 0, Direction));
	}
	return Deepest;
}

void RespondToCrowdPush(FVector& Velocity, const FVector& Pushed) {
	const FVector Flat{ Pushed.X, Pushed.Y, 0. };
	if (Flat.SizeSquared() < FMath::Square(CrowdCollision::MinPushBackForVelocity)) return;
	const FVector Back{ Flat.GetSafeNormal2D() };
	const double Into{ -FVector::DotProduct(Velocity, Back) };
	if (Into <= 0.) return;
	const double Speed{ Velocity.Size2D() };

	// No more heading into the push
	Velocity += Back * Into;
	// Part of that sideways, round what pushed it: the side it already leans to, or its right met head on
	// Its right, walking into the push (along -Back; Y is right of X)
	const FVector Right{ Back.Y, -Back.X, 0. };
	const double Lean{ FVector::DotProduct(Velocity, Right) };
	const FVector Side{ FMath::Abs(Lean) > UE_KINDA_SMALL_NUMBER ? Right * FMath::Sign(Lean) : Right };
	Velocity += Side * (Into * CrowdCollision::SidestepShare);
	Velocity = Velocity.GetClampedToMaxSize2D(Speed);
}

ECrowdWallsState GetCrowdWallsState(const FCrowdGroundFragment& Ground, const FVector& Location, int32 NavGeneration,
	bool bNavmeshBuilding, const FCrowdCollisionLimits& Limits, float MaxHeightChange) {
	if (Ground.WallsNavGeneration == INDEX_NONE) return ECrowdWallsState::Missing;
	if (FMath::Abs(Location.Z - Ground.WallsOrigin.Z) > MaxHeightChange) return ECrowdWallsState::Missing;
	// Somewhere it can be pushed to this frame may be outside the circle the edges were fetched in
	if (FVector::Dist2D(Location, Ground.WallsOrigin) + FMath::Max(Limits.MaxTravelPerFrame, Limits.MaxWalkPerFrame) > Ground.WallsRadius) return ECrowdWallsState::Missing;
	return (Ground.WallsNavGeneration == NavGeneration || bNavmeshBuilding) ? ECrowdWallsState::Current : ECrowdWallsState::OutOfDate;
}

UCrowdCollisionProcessor::UCrowdCollisionProcessor() : EntityQuery(*this) {
	// Navmesh queries need the game thread: the Dynamic navmesh swaps in rebuilt tiles there
	bRequiresGameThreadExecution = true;

	// After the engine's Movement group has moved everyone and the obstacle grid has been updated to match
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	ExecutionOrder.ExecuteAfter.Add(TEXT("MassNavigationObstacleGridProcessor"));
}

void UCrowdCollisionProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FCrowdGroundFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	// Agents a lift has aboard stand where it puts them (UCrowdLiftRiderProcessor)
	EntityQuery.AddTagRequirement<FCrowdLiftRiderTag>(EMassFragmentPresence::None);
	// Read once a frame in Execute, outside the chunks; declared so Mass orders this processor against their other users
	EntityQuery.AddSubsystemRequirement<UMassNavigationSubsystem>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddSubsystemRequirement<UCrowdSettingsSubsystem>(EMassFragmentAccess::ReadOnly);
}

FCrowdCollisionLimits UCrowdCollisionProcessor::GetLimits() const {
	FCrowdCollisionLimits Limits;
	Limits.MaxIterations = MaxIterations;
	Limits.Tolerance = Tolerance;
	Limits.MaxPushPerIteration = MaxPushPerIteration;
	// At most half the walls' circle, or every agent would need its walls fetched again every frame
	Limits.MaxTravelPerFrame = FMath::Min(MaxTravelPerFrame, 0.5f * WallSearchRadius);
	Limits.MaxHeightDifference = MaxHeightDifference;
	Limits.WallSearchRadius = WallSearchRadius;
	return Limits;
}

void UCrowdCollisionProcessor::PrepareBodyWalls(const ARecastNavMesh& Recast, const FCrowdCollisionLimits& Limits, int32 NavGeneration,
	bool bNavmeshBuilding, float StepSearchHeight) {
	// Only agents in a pair can be pushed; those in a pair that overlaps now are the ones worth fetching walls for (the
	// others only meet someone if a push brings them together)
	TBitArray<> bInPair(false, Bodies.Num());
	TBitArray<> bInContact(false, Bodies.Num());
	for (const TPair<int32, int32>& Pair : Pairs) {
		bInPair[Pair.Key] = true;
		bInPair[Pair.Value] = true;
		FVector Direction;
		if (CrowdCollision::OverlapOf(Bodies[Pair.Key], Bodies[Pair.Value], Limits.MaxHeightDifference, 0, Direction) > 0.) {
			bInContact[Pair.Key] = true;
			bInContact[Pair.Value] = true;
		}
	}

	TArray<ECrowdWallsState> States;
	States.SetNumUninitialized(Bodies.Num());
	// Bodies with no ground or in no pair have nothing to fetch: Current here, and skipped below
	for (int32 i{}; i < Bodies.Num(); ++i) {
		const FCrowdGroundFragment* Ground{ BodyGrounds[i] };
		States[i] = Ground && bInPair[i] ? GetCrowdWallsState(*Ground, Bodies[i].Location, NavGeneration, bNavmeshBuilding, Limits, StepSearchHeight)
			: ECrowdWallsState::Current;
	}

	// Fetch within the budget: agents without usable walls first, then out-of-date ones
	int32 FetchesLeft{ CrowdCollision::WallFetchesPerFrame };
	for (const ECrowdWallsState Wanted : { ECrowdWallsState::Missing, ECrowdWallsState::OutOfDate }) {
		for (int32 i{}; i < Bodies.Num() && FetchesLeft > 0; ++i) {
			if (States[i] != Wanted || !bInContact[i]) continue;
			--FetchesLeft;
			FCrowdGroundFragment& Ground{ *BodyGrounds[i] };
			const FVector Probe{ Bodies[i].Location.X, Bodies[i].Location.Y, Ground.LastGround.Z };
			// No navmesh under it: not moved (UCrowdGroundProcessor brings it back)
			States[i] = CrowdCollision::FetchWalls(Recast, Probe, Limits, StepSearchHeight, NavGeneration, Ground)
				? ECrowdWallsState::Current : ECrowdWallsState::Missing;
			if (States[i] == ECrowdWallsState::Missing) Ground.WallsNavGeneration = INDEX_NONE;
		}
	}

	for (int32 i{}; i < Bodies.Num(); ++i) {
		FCrowdGroundFragment* Ground{ BodyGrounds[i] };
		if (!Ground || !bInPair[i]) continue;
		FCrowdBody& Body{ Bodies[i] };
		// Its walls don't cover where it could be pushed: not moved this frame
		if (States[i] == ECrowdWallsState::Missing) {
			Body.bImmovable = true;
			continue;
		}
		Body.Walls = Ground->Walls;
		// Already through a wall (the engine's movement since last frame, steering pressing it into the wall): the passes
		// don't push it, and the final check cuts its move from last frame at that wall, so it ends inside
		bool bThroughWall{ false };
		MoveInsideCrowdWalls(Ground->LastGround, Body.Location, Ground->Walls, bThroughWall);
		if (bThroughWall) Body.bImmovable = true;
	}
}

void UCrowdCollisionProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UWorld* World{ ExecutionContext.GetWorld() };
	const UMassNavigationSubsystem* Navigation{ World ? World->GetSubsystem<UMassNavigationSubsystem>() : nullptr };
	if (!Navigation) return;
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	// Walls come from a Recast navmesh; with none (or another kind), agents are pushed freely and UCrowdGroundProcessor
	// keeps them on the navmesh
	const ARecastNavMesh* Recast{ NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance()) : nullptr };
	FCrowdCollisionLimits Limits{ GetLimits() };
	// A long frame (a hitch, the first after unpausing) walks agents further: they still count as walked, not put there,
	// so the guarantee holds. At most half the walls' circle (beyond that, a frame of over ~0.4 s, it starts afresh)
	Limits.MaxWalkPerFrame = FMath::Min(FMath::Max(Limits.MaxWalkPerFrame, CrowdCollision::MaxWalkSpeed * ExecutionContext.GetDeltaTimeSeconds()), 0.5f * WallSearchRadius);

	// Live PersonalSpace setting, m to cm: the body radius of agents whose personality doesn't set one
	const UCrowdSettingsSubsystem* SettingsSubsystem{ World->GetSubsystem<UCrowdSettingsSubsystem>() };
	const float DefaultBodyRadius{ (SettingsSubsystem ? SettingsSubsystem->GetSettings() : FCrowdSettings()).PersonalSpace * 100.f };

	// 1. Every agent, in one list: the solve moves agents of different chunks together
	Bodies.Reset();
	BodyTransforms.Reset();
	BodyVelocities.Reset();
	BodyGrounds.Reset();
	BodyIndex.Reset();
	float LargestBodyRadius{ DefaultBodyRadius };
	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
		const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };
		const auto Crowds{ ChunkContext.GetFragmentView<FCrowdAgentFragment>() };
		const auto Grounds{ ChunkContext.GetMutableFragmentView<FCrowdGroundFragment>() };
		const auto Velocities{ ChunkContext.GetMutableFragmentView<FMassVelocityFragment>() };

		for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
			FCrowdBody Body;
			Body.Location = Transforms[i].GetTransform().GetLocation();
			Body.Radius = Crowds[i].Personality.GetPersonalSpace(DefaultBodyRadius);
			// Where it ended last frame (UCrowdGroundProcessor's last position for it), the final check's start. Not when it has
			// none, or was moved there by something other than walking (too far for a frame)
			const FCrowdGroundFragment* LastFrame{ Grounds.IsEmpty() ? nullptr : &Grounds[i] };
			const bool bWalkedFromLastFrame{ LastFrame && LastFrame->bHasGround
				&& FVector::DistSquared2D(LastFrame->LastGround, Body.Location) <= FMath::Square(Limits.MaxWalkPerFrame) };
			Body.Previous = bWalkedFromLastFrame ? LastFrame->LastGround : Body.Location;
			LargestBodyRadius = FMath::Max(LargestBodyRadius, Body.Radius);

			BodyIndex.Add(ChunkContext.GetEntity(i), Bodies.Num());
			Bodies.Add(Body);
			BodyTransforms.Add(&Transforms[i]);
			BodyVelocities.Add(Velocities.IsEmpty() ? nullptr : &Velocities[i]);
			// Kept inside the walls once it has been on the navmesh (and only with walls to ask for)
			BodyGrounds.Add(Recast && !Grounds.IsEmpty() && Grounds[i].bHasGround ? &Grounds[i] : nullptr);
		}
	});
	if (Bodies.Num() < 2) return;

	// 2. Pairs that may touch this frame (pushed apart by the passes), and pairs that can meet this frame (checked by the
	// final check): each ends within max(MaxWalkPerFrame, MaxTravelPerFrame) of where it starts the frame. Each pair once; other
	// entities in the grid (not crowd agents) are left out
	Pairs.Reset();
	MeetPairs.Reset();
	const double MeetMargin{ Limits.MeetMargin() };
	const FNavigationObstacleHashGrid2D& Grid{ Navigation->GetObstacleGrid() };
	TArray<FMassNavigationObstacleItem, TInlineAllocator<32>> Neighbours;
	for (int32 i{}; i < Bodies.Num(); ++i) {
		const double Reach{ double(Bodies[i].Radius) + LargestBodyRadius + MeetMargin };
		const FVector Extent{ Reach, Reach, 0.f };
		Neighbours.Reset();
		Grid.Query(FBox(Bodies[i].Location - Extent, Bodies[i].Location + Extent), Neighbours);
		for (const FMassNavigationObstacleItem& Item : Neighbours) {
			const int32* Other{ BodyIndex.Find(Item.Entity) };
			if (!Other || *Other <= i) continue;
			// The grid query is a box: leave out its corners
			const double Radii{ double(Bodies[i].Radius) + Bodies[*Other].Radius };
			const double DistanceSquared{ FVector::DistSquared2D(Bodies[i].Location, Bodies[*Other].Location) };
			if (DistanceSquared > FMath::Square(Radii + MeetMargin)) continue;
			MeetPairs.Emplace(i, *Other);
			if (DistanceSquared <= FMath::Square(Radii + Limits.NeighbourMargin)) Pairs.Emplace(i, *Other);
		}
	}
	if (Pairs.IsEmpty()) return;

	// 3. Walls for the agents that can be pushed
	if (Recast) {
		const UWaypointHandlerSubsystem* Waypoints{ World->GetSubsystem<UWaypointHandlerSubsystem>() };
		const int32 NavGeneration{ Waypoints ? Waypoints->GetNavGeneration() : 0 };
		const bool bNavmeshBuilding{ NavSys->IsNavigationBuildInProgress() };
		// The same "under the agent" as UCrowdGroundProcessor's
		const float StepSearchHeight{ GetDefault<UCrowdGroundProcessor>()->GetLimits().StepSearchHeight };
		PrepareBodyWalls(*Recast, Limits, NavGeneration, bNavmeshBuilding, StepSearchHeight);
	}

	// 4. The solve
	SolveCrowdCollisions(Bodies, Pairs, MakeCrowdNeighbours(Bodies.Num(), MeetPairs), Limits);

	// 5. Write back
	for (int32 i{}; i < Bodies.Num(); ++i) {
		const FCrowdBody& Body{ Bodies[i] };
		const FVector Moved{ (Body.Location - Body.Start) * FVector(1., 1., 0.) };
		if (Moved.IsNearlyZero(0.01)) continue;
		BodyTransforms[i]->GetMutableTransform().SetLocation(Body.Location);

		// Pushed: it no longer heads into what pushed it, and steps round it instead
		if (FMassVelocityFragment* Velocity{ BodyVelocities[i] }) RespondToCrowdPush(Velocity->Value, Body.Pushed);
	}
}
