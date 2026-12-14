#include "CrowdPassing.h"

#include "MassNavigationFragments.h"

FVector CrowdPassing::IntendedVelocity(const FMassMoveTargetFragment& MoveTarget) {
	if (MoveTarget.GetCurrentAction() != EMassMovementAction::Move || MoveTarget.DistanceToGoal <= 0.f) return FVector::ZeroVector;
	return FVector(MoveTarget.Forward.X, MoveTarget.Forward.Y, 0.).GetSafeNormal() * MoveTarget.DesiredSpeed.Get();
}

float CrowdPassing::HalfWidthFor(float Radius, const FCrowdPassingTuning& Tuning) {
	return Radius * 2.f + Tuning.WidthMarginCm;
}

FBox CrowdPassing::LookAheadBox(const FVector& Location, const FVector& Forward, float Reach, float HalfWidth) {
	const FVector Centre{ Location + Forward * (Reach * 0.5f) };
	const float Half{ Reach * 0.5f + HalfWidth };
	return FBox(Centre - FVector(Half, Half, 0.), Centre + FVector(Half, Half, 0.));
}

FVector CrowdPassing::LeftOf(const FVector& Forward) {
	return FVector(Forward.Y, -Forward.X, 0.);
}

float CrowdPassing::Ask(float Ahead, float Lateral, float Reach, float HalfWidth) {
	if (Reach <= 0.f || HalfWidth <= 0.f || Ahead <= 0.f || Ahead >= Reach || FMath::Abs(Lateral) >= HalfWidth) return 0.f;
	// Nearer is more urgent; one right in line more than one near the edge of its width
	return (1.f - Ahead / Reach) * (1.f - EdgeAsk * FMath::Abs(Lateral) / HalfWidth);
}

bool CrowdPassing::IsOncoming(const FVector& Forward, const FVector& OtherForward, float MinOpposition) {
	return FVector::DotProduct(Forward, OtherForward) <= -MinOpposition;
}

float CrowdPassing::AskOfNeighbour(const FVector& Forward, const FVector& Offset, const FVector& Velocity, float HalfWidth, float Reach, const FCrowdPassingTuning& Tuning) {
	const float Ahead{ float(FVector::DotProduct(Offset, Forward)) };
	if (Ahead <= 0.f || Ahead >= Reach) return 0.f;
	const float Lateral{ float(FVector::DotProduct(Offset, LeftOf(Forward))) };
	if (FMath::Abs(Lateral) >= HalfWidth) return 0.f;
	const float Speed{ float(Velocity.Size2D()) };
	// A speed of nothing has no heading (and nothing to divide by)
	if (Speed < FMath::Max(Tuning.MinSpeedCmPerSecond, 1.f)) return 0.f;
	if (!IsOncoming(Forward, FVector(Velocity.X / Speed, Velocity.Y / Speed, 0.), Tuning.MinOpposition)) return 0.f;
	return Ask(Ahead, Lateral, Reach, HalfWidth);
}

float CrowdPassing::ReachFor(float Speed, float AvoidanceSeconds, float DetectionCm, const FCrowdPassingTuning& Tuning) {
	// (The floor never above the detection distance either: an avoidance set to look nearer than MinReachCm wins)
	const float Floor{ FMath::Min(Tuning.MinReachCm, DetectionCm) };
	return FMath::Clamp(Speed * AvoidanceSeconds * Tuning.HorizonShare, Floor, FMath::Max(DetectionCm, 0.f));
}

FVector CrowdPassing::SideAcceleration(const FVector& Forward, float TotalAsk, float Defiance, const FCrowdPassingTuning& Tuning) {
	if (TotalAsk <= 0.f) return FVector::ZeroVector;
	const float Give{ 1.f - Tuning.DefianceDamping * FMath::Clamp(Defiance, 0.f, 1.f) };
	const float Stride{ float(FMath::Max(1, Tuning.FrameStride)) };
	return LeftOf(Forward) * (Tuning.bKeepLeft ? 1.f : -1.f) * (Tuning.MaxSideAccelerationCmPerSecond2 * FMath::Min(TotalAsk, Tuning.MaxAsk) * Give * Stride);
}
