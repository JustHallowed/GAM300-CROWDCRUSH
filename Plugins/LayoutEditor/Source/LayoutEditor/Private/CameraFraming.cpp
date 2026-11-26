#include "CameraFraming.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "CrowdSimulationSubsystem.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

namespace CameraFraming {
	/** Points on the ring around the target that are checked for a clear line of sight (plus the target itself) */
	constexpr int32 RingPoints = 8;

	/**
	 * Pitches tried, as offsets from the preferred one, plus fixed ones (a steep one over walls, shallow ones under low
	 * ceilings: at 20° a ceiling 1.5 m over the target still leaves about 3.5 m), degrees
	 */
	constexpr double PitchOffsets[] = { 0.0, 15.0, -15.0 };
	constexpr double ExtraPitches[] = { 75.0, 30.0, 20.0 };

	/**
	 * Limits for the pitches made from the caller's one: a caller asking for a level or straight-down view (e.g. a
	 * screenshot) still gets one that looks down at the crowd from the side, which is what the scoring assumes
	 */
	constexpr double MinPitch = 20.0;
	constexpr double MaxPitch = 85.0;

	/** Yaws tried, as offsets from the preferred one (degrees) */
	constexpr double YawOffsets[] = { 0.0, 45.0, -45.0, 90.0, -90.0, 135.0, -135.0, 180.0 };

	/**
	 * Scoring of a view: seeing the crowd counts most (a whole point seen outweighs any closeness to the view asked for),
	 * then a full turn round, a 90° change of pitch and a camera pushed right up to the target each cost this much
	 */
	constexpr double VisibilityWeight = 1000.0;
	constexpr double YawPenalty = 10.0;
	constexpr double PitchPenalty = 10.0;
	constexpr double ClosenessPenalty = 20.0;

	/** A trace that gets this close to its point counts as reaching it (cm) */
	constexpr double ReachTolerance = 5.0;

	/** A target in geometry is moved out in steps of this, up to the most, up first then sideways (cm) */
	constexpr double FreeSpaceStep = 25.0;
	constexpr double MaxFreeSpaceShift = 200.0;
	constexpr int32 FreeSpaceDirections = 8;

	/** Focusing on objects: the camera's distance for their radius, and its limits for small objects and whole floors (cm) */
	constexpr double DistancePerRadius = 3.0;
	constexpr double MinObjectDistance = 400.0;
	constexpr double MaxObjectDistance = 30000.0;

	/** The closest useful view of objects, as a share of the distance asked for (if closer than the request's own) */
	constexpr double MinDistanceShare = 0.5;

	/** Focusing on objects: the preferred angle down at them, degrees */
	constexpr double ObjectPitch = 35.0;

	bool IsClear(const UWorld& World, const FVector& From, const FVector& To, const FCollisionQueryParams& Params) {
		FHitResult Hit;
		return !World.LineTraceSingleByChannel(Hit, From, To, ECC_Camera, Params) || FVector::Dist(Hit.Location, To) <= ReachTolerance;
	}

	bool Overlaps(const UWorld& World, const FVector& Point, const FCollisionShape& Sphere, const FCollisionQueryParams& Params) {
		return World.OverlapAnyTestByChannel(Point, FQuat::Identity, ECC_Camera, Sphere, Params);
	}

	/**
	 * Point if Sphere there is clear of geometry, otherwise the nearest clear point found in steps of FreeSpaceStep up
	 * to MaxFreeSpaceShift away: straight up first at each step, then sideways starting towards Yaw. Unset if none.
	 */
	TOptional<FVector> FindFreePoint(const UWorld& World, const FVector& Point, double Yaw, const FCollisionShape& Sphere,
		const FCollisionQueryParams& Params) {
		if (!Overlaps(World, Point, Sphere, Params)) {
			return Point;
		}
		for (double Shift = FreeSpaceStep; Shift <= MaxFreeSpaceShift; Shift += FreeSpaceStep) {
			const FVector Up = Point + FVector(0.0, 0.0, Shift);
			if (!Overlaps(World, Up, Sphere, Params)) {
				return Up;
			}
			for (int32 Index = 0; Index < FreeSpaceDirections; ++Index) {
				const FVector Side = Point + FRotator(0.0, Yaw + 360.0 * Index / FreeSpaceDirections, 0.0).Vector() * Shift;
				if (!Overlaps(World, Side, Sphere, Params)) {
					return Side;
				}
			}
		}
		return {};
	}

	/**
	 * The points to see: the target, and the points of a ring around it that the target itself sees (a ring point
	 * inside or behind a wall next to the spot isn't part of what there is to see)
	 */
	TArray<FVector> PointsToSee(const UWorld& World, const FVector& Target, double Radius, const FCollisionQueryParams& Params) {
		TArray<FVector> Points = { Target };
		for (int32 Index = 0; Index < RingPoints; ++Index) {
			const double Angle = 2.0 * UE_DOUBLE_PI * Index / RingPoints;
			const FVector Point = Target + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * Radius;
			if (IsClear(World, Target, Point, Params)) {
				Points.Add(Point);
			}
		}
		return Points;
	}

	/** Share of Points seen from Camera */
	float MeasureVisibility(const UWorld& World, const FVector& Camera, TConstArrayView<FVector> Points, const FCollisionQueryParams& Params) {
		int32 Seen = 0;
		for (const FVector& Point : Points) {
			Seen += IsClear(World, Camera, Point, Params);
		}
		return float(Seen) / float(Points.Num());
	}
}

FCameraFramingResult FrameCameraOn(const UWorld& World, const FCameraFramingRequest& Request) {
	using namespace CameraFraming;

	FCollisionQueryParams Params(SCENE_QUERY_STAT(CameraFraming), false);
	for (const AActor* Actor : Request.IgnoredActors) {
		Params.AddIgnoredActor(Actor);
	}
	const FCollisionShape Sphere = FCollisionShape::MakeSphere(float(Request.CameraRadius));

	// A target in a pillar or against a wall: every sweep from it would start inside, so look at free space next to it.
	// Sideways it moves towards the preferred camera first (the camera sits behind the view direction).
	const FVector AskedTarget = Request.Focus + FVector(0.0, 0.0, Request.TargetHeight);
	const FVector Target = FindFreePoint(World, AskedTarget, Request.Yaw + 180.0, Sphere, Params).Get(AskedTarget);
	const TArray<FVector> Points = PointsToSee(World, Target, Request.FocusRadius, Params);

	TArray<double, TInlineAllocator<UE_ARRAY_COUNT(PitchOffsets) + UE_ARRAY_COUNT(ExtraPitches)>> Pitches;
	for (const double Offset : PitchOffsets) {
		Pitches.AddUnique(FMath::Clamp(Request.Pitch + Offset, MinPitch, MaxPitch));
	}
	for (const double Pitch : ExtraPitches) {
		Pitches.AddUnique(Pitch);
	}

	FCameraFramingResult Best;
	double BestScore = -TNumericLimits<double>::Max();
	for (const double Pitch : Pitches) {
		for (const double YawOffset : YawOffsets) {
			// From the target out to where the camera would be: behind the view direction, and up by the pitch
			const FRotator View(-Pitch, Request.Yaw + YawOffset, 0.0);
			const FVector Back = -View.Vector();
			FVector Camera = Target + Back * Request.Distance;

			// Out until something is in the way (a wall, pillar, the slab above), keeping clear of it
			FHitResult Hit;
			if (World.SweepSingleByChannel(Hit, Target, Camera, FQuat::Identity, ECC_Camera, Sphere, Params)) {
				if (Hit.bStartPenetrating) {
					continue;	// The target is still inside geometry (no free space near it)
				}
				Camera = Hit.Location;
			}
			const double Distance = FVector::Dist(Camera, Target);
			if (Distance < Request.MinDistance) {
				continue;
			}

			const float Visibility = MeasureVisibility(World, Camera, Points, Params);
			const double Score = Visibility * VisibilityWeight
				- FMath::Abs(YawOffset) / 180.0 * YawPenalty
				- FMath::Abs(Pitch - Request.Pitch) / 90.0 * PitchPenalty
				- (1.0 - Distance / Request.Distance) * ClosenessPenalty;
			if (Score > BestScore) {
				BestScore = Score;
				Best.Location = Camera;
				Best.Rotation = (Target - Camera).Rotation();
				Best.Visibility = Visibility;
				Best.bFullyVisible = Visibility >= 1.f;
			}
		}
	}

	// Nowhere far enough from the target (an enclosed spot): just above it, looking down
	if (BestScore == -TNumericLimits<double>::Max()) {
		const FVector Top = Target + FVector(0.0, 0.0, Request.Distance);
		FVector Camera = Top;
		FHitResult Hit;
		if (World.SweepSingleByChannel(Hit, Target, Top, FQuat::Identity, ECC_Camera, Sphere, Params)) {
			if (!Hit.bStartPenetrating) {
				Camera = Hit.Location;
			} else if (World.LineTraceSingleByChannel(Hit, Target, Top, ECC_Camera, Params)) {
				// The target is buried: at least stop under the first thing above it, not somewhere beyond it
				Camera = Hit.Location - FVector(0.0, 0.0, Request.CameraRadius);
			}
		}
		// Still in geometry (a buried target): the nearest free point there is, if any
		Camera = FindFreePoint(World, Camera, Request.Yaw + 180.0, Sphere, Params).Get(Camera);
		Best.Location = Camera;
		Best.Rotation = FRotator(-90.0, Request.Yaw, 0.0);
		Best.Visibility = MeasureVisibility(World, Camera, Points, Params);
		Best.bFullyVisible = Best.Visibility >= 1.f;
	}
	return Best;
}

FCameraFramingRequest MakePlayerFramingRequest(const UWorld& World, const FVector& Focus) {
	FCameraFramingRequest Request;
	Request.Focus = Focus;
	if (const APlayerController* Controller = World.GetFirstPlayerController()) {
		Request.Yaw = Controller->GetControlRotation().Yaw;
	}
	UCrowdSimulationSubsystem::ForEachPlayerTool(World, [&Request](AActor& Actor) { Request.IgnoredActors.Add(&Actor); });
	return Request;
}

TOptional<FCameraFramingRequest> MakeObjectFramingRequest(const UWorld& World, TConstArrayView<AActor*> Objects) {
	using namespace CameraFraming;

	FBox Bounds(ForceInit);
	for (const AActor* Object : Objects) {
		if (!IsValid(Object)) {
			continue;
		}
		const FBox ObjectBounds = Object->GetComponentsBoundingBox(true);
		// Without any component to measure: its place
		Bounds += ObjectBounds.IsValid ? ObjectBounds : FBox(Object->GetActorLocation(), Object->GetActorLocation());
	}
	if (!Bounds.IsValid) {
		return {};
	}

	const double Radius = Bounds.GetExtent().Size();
	FCameraFramingRequest Request = MakePlayerFramingRequest(World, Bounds.GetCenter());
	Request.TargetHeight = 0.0;
	Request.Pitch = ObjectPitch;
	Request.Distance = FMath::Clamp(Radius * DistancePerRadius, MinObjectDistance, MaxObjectDistance);
	Request.MinDistance = FMath::Min(Request.MinDistance, Request.Distance * MinDistanceShare);
	Request.FocusRadius = FMath::Min(Radius, Request.FocusRadius);
	for (const AActor* Object : Objects) {
		if (IsValid(Object)) {
			Request.IgnoredActors.Add(Object);
		}
	}
	return Request;
}
