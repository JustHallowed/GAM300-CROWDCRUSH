#include "CameraFraming.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"

namespace CameraFraming {
	/** Points on the ring around the target that are checked for a clear line of sight (plus the target itself) */
	constexpr int32 RingPoints = 8;

	/** Pitches tried, as offsets from the preferred one, and the limits they're kept in (degrees) */
	constexpr double PitchOffsets[] = { 0.0, 15.0, -15.0 };
	constexpr double ExtraPitches[] = { 75.0, 30.0 };
	constexpr double MinPitch = 20.0;
	constexpr double MaxPitch = 85.0;

	/** Yaws tried, as offsets from the preferred one (degrees) */
	constexpr double YawOffsets[] = { 0.0, 45.0, -45.0, 90.0, -90.0, 135.0, -135.0, 180.0 };

	/** A trace that gets this close to its point counts as reaching it (cm) */
	constexpr double ReachTolerance = 5.0;

	bool IsClear(const UWorld& World, const FVector& From, const FVector& To, const FCollisionQueryParams& Params) {
		FHitResult Hit;
		return !World.LineTraceSingleByChannel(Hit, From, To, ECC_Camera, Params) || FVector::Dist(Hit.Location, To) <= ReachTolerance;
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
	const FVector Target = Request.Focus + FVector(0.0, 0.0, Request.TargetHeight);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(CameraFraming), false);
	for (const AActor* Actor : Request.IgnoredActors) {
		Params.AddIgnoredActor(Actor);
	}
	const FCollisionShape Sphere = FCollisionShape::MakeSphere(float(Request.CameraRadius));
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
					continue;	// The target itself is inside geometry from here
				}
				Camera = Hit.Location;
			}
			const double Distance = FVector::Dist(Camera, Target);
			if (Distance < Request.MinDistance) {
				continue;
			}

			// Seeing the crowd counts most, then staying close to the view asked for
			const float Visibility = MeasureVisibility(World, Camera, Points, Params);
			const double Score = Visibility * 1000.0
				- FMath::Abs(YawOffset) / 180.0 * 10.0
				- FMath::Abs(Pitch - Request.Pitch) / 90.0 * 10.0
				- (1.0 - Distance / Request.Distance) * 20.0;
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
		FVector Camera = Target + FVector(0.0, 0.0, Request.Distance);
		FHitResult Hit;
		if (World.SweepSingleByChannel(Hit, Target, Camera, FQuat::Identity, ECC_Camera, Sphere, Params) && !Hit.bStartPenetrating) {
			Camera = Hit.Location;
		}
		Best.Location = Camera;
		Best.Rotation = FRotator(-90.0, Request.Yaw, 0.0);
		Best.Visibility = MeasureVisibility(World, Camera, Points, Params);
		Best.bFullyVisible = Best.Visibility >= 1.f;
	}
	return Best;
}
