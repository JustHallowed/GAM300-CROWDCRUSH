#pragma once

#include "CoreMinimal.h"

class AActor;
class UWorld;

/** What FrameCameraOn should show, and the view it prefers when that view is clear */
struct FCameraFramingRequest {
	/** The point to show, e.g. a congestion's worst spot (at people's feet) */
	FVector Focus = FVector::ZeroVector;

	/** The camera aims this far above Focus (people's bodies), cm */
	double TargetHeight = 100.0;

	/** The area around the target that should be in view too (the crowd around the spot), cm */
	double FocusRadius = 300.0;

	/** Preferred direction to look along (degrees), e.g. the camera's current yaw, so the view doesn't spin round */
	double Yaw = 0.0;

	/** Preferred angle down at the target, degrees */
	double Pitch = 51.0;

	/** Preferred distance from the target, cm */
	double Distance = 1920.0;

	/** A camera pushed closer than this by walls or ceilings isn't a useful view, cm */
	double MinDistance = 400.0;

	/** Clearance kept between the camera and any geometry, cm */
	double CameraRadius = 30.0;

	/** Not counted as blocking, e.g. the player's pawn and the gizmo */
	TArray<const AActor*> IgnoredActors;
};

struct FCameraFramingResult {
	FVector Location = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;

	/** Share of the points around the target (the target and a ring of FocusRadius) seen without anything in the way, 0..1 */
	float Visibility = 0.f;

	bool bFullyVisible = false;
};

/**
 * A camera location and rotation that sees Request.Focus: the preferred view if nothing is in the way, otherwise the
 * clearest of other directions and pitches around it. The camera stops short of walls, pillars and ceilings (it stays
 * under the next floor's slab). With nothing fully clear, the best partial view.
 *
 * A target (Focus + TargetHeight) inside geometry or within CameraRadius of it (a spot at a pillar, a wall) is first
 * moved to the nearest free point found within about 2 m, up or sideways; the views are taken of that point. The
 * camera is never left inside geometry when there is free space within that distance of the spot; only a spot buried
 * deeper than that can give one that is.
 *
 * Traces the ECC_Camera channel: layout walls, floors, pillars and boxes block it; click-only volumes (throughput gates,
 * lane zones, spawner markers) and the crowd don't. Imported models without collision aren't seen. Meant for the
 * replay's congestion jumps, focusing on objects and screenshots (e.g. a scene capture placed with the result).
 */
LAYOUTEDITOR_API FCameraFramingResult FrameCameraOn(const UWorld& World, const FCameraFramingRequest& Request);

/**
 * A request to frame Focus from the player's point of view: the preferred yaw is the first player controller's control
 * yaw (0 without one), so the view doesn't spin round, and the player's pawn and the actors it owns (the gizmo) don't
 * count as blocking (UCrowdSimulationSubsystem::ForEachPlayerTool). The rest is the request's defaults.
 */
LAYOUTEDITOR_API FCameraFramingRequest MakePlayerFramingRequest(const UWorld& World, const FVector& Focus);

/**
 * A request to show Objects from the player's point of view, as far back as their size needs (up to 300 m; only their
 * middle is checked to be in sight). The objects themselves don't count as blocking, so next to a wall the camera can
 * end up inside a large one. Unset if there's nothing to show.
 */
LAYOUTEDITOR_API TOptional<FCameraFramingRequest> MakeObjectFramingRequest(const UWorld& World, TConstArrayView<AActor*> Objects);
