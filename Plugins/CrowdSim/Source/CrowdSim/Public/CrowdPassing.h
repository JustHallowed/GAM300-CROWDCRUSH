#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneTuning.h"

struct FMassMoveTargetFragment;

// How two agents walking towards each other pass: each steers to its own left (as people keep left in Singapore, and as lanes do), so
// they slide past each other instead of mirroring each other into a stand-off. The maths, free of the world (UCrowdPassingProcessor
// applies it). All vectors are in the floor plane (Z ignored); Unreal's X is forward and Y is right
namespace CrowdPassing {
	// How much an agent right at the edge of the width asks of this one, as a share of one right in line at the same distance
	constexpr float EdgeAsk{ 0.5f };

	// The agent's own left for its heading Forward (unit): Cross(Forward, Up), as Mass's GetLeftDirection. (Y is right in Unreal, so
	// this is (Forward.Y, -Forward.X))
	CROWDSIM_API FVector LeftOf(const FVector& Forward);

	/**
	 * How much an oncoming agent asks of this one, 0..1: nothing when it is behind, beyond Reach ahead, or its line is at or beyond
	 * HalfWidth to the side (already passing with room); most when it is close and right in the way, falling to 0 at Reach and
	 * (by EdgeAsk) at the edge of the width.
	 * Ahead: how far in front along this agent's heading it is; Lateral: how far to the side of it (either)
	 */
	CROWDSIM_API float Ask(float Ahead, float Lateral, float Reach, float HalfWidth);

	// Whether another agent's heading is against this one's (both unit vectors): the dot product at or under -MinOpposition
	CROWDSIM_API bool IsOncoming(const FVector& Forward, const FVector& OtherForward, float MinOpposition);

	/**
	 * What one other agent asks of an agent heading along Forward (unit): Offset is where it is relative to this one, Velocity the
	 * velocity it means to walk at (the processor passes its move target's, not its actual velocity, so a stalled pair still passes); Reach is how far this agent looks (ReachFor). 0 if it is too slow to have a heading, not oncoming, or not in the way (Ask). The position is judged first: most
	 * neighbours in a crowd are out of the way
	 */
	CROWDSIM_API float AskOfNeighbour(const FVector& Forward, const FVector& Offset, const FVector& Velocity, float HalfWidth, float Reach, const FCrowdPassingTuning& Tuning);

	/**
	 * How far ahead an agent walking at Speed looks: HorizonShare of the avoidance's predictive time (AvoidanceSeconds) at its speed,
	 * within MinReachCm and the avoidance's detection distance (DetectionCm), so passing and avoidance look as far as each other
	 */
	CROWDSIM_API float ReachFor(float Speed, float AvoidanceSeconds, float DetectionCm, const FCrowdPassingTuning& Tuning);

	/**
	 * The sideways acceleration (cm/s^2) a total Ask (the sum over the oncoming agents) gives an agent heading along Forward: to its
	 * left, at most MaxAsk times MaxSideAccelerationCmPerSecond2, less for a defiant agent (Defiance 0..1), and scaled up by the
	 * frame stride (the force is applied one frame in FrameStride, so the average is the same)
	 */
	CROWDSIM_API FVector SideAcceleration(const FVector& Forward, float TotalAsk, float Defiance, const FCrowdPassingTuning& Tuning);

	// The velocity an agent means to walk at: its move target's way at its desired speed while it walks towards a goal, else nothing.
	// Not its actual velocity: two agents that avoidance has braked to a stand-off still mean to walk at each other, and must go on
	// passing until they are past (on their velocities they fell under MinSpeed, passing let go of them and they stayed stuck)
	CROWDSIM_API FVector IntendedVelocity(const FMassMoveTargetFragment& MoveTarget);

	// How far to the side of an agent of Radius another counts as in its way: both bodies taken as this agent's size, and the margin
	CROWDSIM_API float HalfWidthFor(float Radius, const FCrowdPassingTuning& Tuning);

	// The box ahead of an agent at Location heading along Forward (unit) that holds everyone Ask can count: Reach ahead, HalfWidth to either side
	CROWDSIM_API FBox LookAheadBox(const FVector& Location, const FVector& Forward, float Reach, float HalfWidth);
}
