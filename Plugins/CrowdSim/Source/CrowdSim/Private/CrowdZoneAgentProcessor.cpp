#include "CrowdZoneAgentProcessor.h"
#include "CrowdHurry.h"
#include "CrowdLiftRiderTag.h"
#include "CrowdAgentFragment.h"
#include "CrowdZoneSubsystem.h"
#include "CrowdLanePreference.h"
#include "CrowdLaneRouting.h"
#include "CrowdLaneSettings.h"
#include "CrowdSettingsSubsystem.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassSignalSubsystem.h"
#include "MassStateTreeTypes.h"

UCrowdZoneAgentProcessor::UCrowdZoneAgentProcessor() : EntityQuery(*this) {
	// Reads and writes the zone subsystem, which lives on the game thread
	bRequiresGameThreadExecution = true;

	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	ExecutionOrder.ExecuteBefore.Add(TEXT("CrowdCollisionProcessor"));
	ExecutionOrder.ExecuteBefore.Add(TEXT("CrowdGroundProcessor"));
}

void UCrowdZoneAgentProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	// Agents a lift has aboard are not on a belt or in a lane (UCrowdLiftRiderProcessor)
	EntityQuery.AddTagRequirement<FCrowdLiftRiderTag>(EMassFragmentPresence::None);
	// What steering integrates and the engine's movement makes its velocity next frame: keeping to a lane on a belt edits it
	EntityQuery.AddRequirement<FMassDesiredMovementFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	// Its walking speed without a profile (given back after standing on a belt)
	EntityQuery.AddConstSharedRequirement<FMassMovementParameters>(EMassFragmentPresence::Optional);
}

void UCrowdZoneAgentProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(ExecutionContext.GetWorld()) };
	if (!Zones) return;
	const bool bBelts{ Zones->HasBelts() };
	const bool bRestoreSpeeds{ bBelts || bHadBelts };
	bHadBelts = bBelts;
	const bool bCount{ Zones->WantsAgentLocations() };
	const bool bGates{ Zones->HasGates() };
	if (!bRestoreSpeeds && !bCount && !bGates) return;
	const float DeltaTime{ ExecutionContext.GetDeltaTimeSeconds() };
	// Slower than this an agent is standing (lingering, nudged about where it waits), not going through a zone
	const double MinMovingSpeedSquared{ FMath::Square(double(UCrowdLaneSettings::Get().Flow.MinMovingSpeed)) };
	Samples.Reset();
	// The body radius of agents whose personality doesn't set one (as UCrowdCollisionProcessor), m to cm
	const UCrowdSettingsSubsystem* CrowdSettings{ ExecutionContext.GetWorld()->GetSubsystem<UCrowdSettingsSubsystem>() };
	const float DefaultBodyRadius{ (CrowdSettings ? CrowdSettings->GetSettings() : FCrowdSettings()).PersonalSpace * 100.f };
	// The slowest pace a lane claim assumes: an agent's speed, as the gate takes it, is never lower
	const float MinQueueSpeed{ UCrowdLaneSettings::Get().LaneChoice.MinClaimSpeed };
	const FCrowdBeltTuning& BeltTuning{ UCrowdLaneSettings::Get().Belts };
	const FCrowdFlowTuning& FlowTuning{ UCrowdLaneSettings::Get().Flow };

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
		const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };
		const auto Velocities{ ChunkContext.GetMutableFragmentView<FMassVelocityFragment>() };
		const auto DesiredMovements{ ChunkContext.GetMutableFragmentView<FMassDesiredMovementFragment>() };
		const auto MoveTargets{ ChunkContext.GetMutableFragmentView<FMassMoveTargetFragment>() };
		const auto ShortPaths{ ChunkContext.GetMutableFragmentView<FMassNavMeshShortPathFragment>() };
		const auto Crowd{ ChunkContext.GetFragmentView<FCrowdAgentFragment>() };
		const FMassMovementParameters* Movement{ ChunkContext.GetConstSharedFragmentPtr<FMassMovementParameters>() };

		for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
			FTransform& Transform{ Transforms[i].GetMutableTransform() };
			const bool bMoving{ !Velocities.IsEmpty() && Velocities[i].Value.SizeSquared2D() > MinMovingSpeedSquared };
			if (bCount) Samples.Add({ ChunkContext.GetEntity(i), Transform.GetLocation(), bMoving, Velocities.IsEmpty() ? FVector::ZeroVector : Velocities[i].Value });

			// At a zone with a Max inside (a gantry taken): it joins the queue, or keeps its place in it, by asking every frame
			// (FCrowdZoneGate::AskToEnter). How it queues (walking to its place, stepping up) is its StateTree's Queue At Gate,
			// woken below; here it's only kept from going past its place towards the mouth (between its StateTree noticing and
			// its queue walk, its walk along its route would take it in)
			const float PersonalSpace{ Crowd[i].Personality.GetPersonalSpace(DefaultBodyRadius) };
			// Its own speed; without a profile its move target's (never so slow its place let in lapses before it gets there)
			const float Speed{ FMath::Max(Crowd[i].Personality.WalkSpeed > 0.f ? Crowd[i].Personality.WalkSpeed
				: (MoveTargets.IsEmpty() ? 0.f : MoveTargets[i].DesiredSpeed.Get()), MinQueueSpeed) };
			FVector Place, Inward;
			// A hurried agent asks as the briefer, less patient one it is now (it cuts in more readily): worked out only where there is a gate to ask
			// (its speed here is its own baseline; Queue At Gate's walk to its place is the hurried one)
			if (bGates && !Zones->AskToWalkOn(ChunkContext.GetEntity(i), Transform.GetLocation(), PersonalSpace, Speed, Place, Inward,
				CrowdHurry::TraitsOf(Crowd[i]).Patience, CrowdHurry::TraitsOf(Crowd[i]).Pace)) {
				// Past it: no further in, and back out no faster than it walks (its place can jump back by a metre when someone
				// cuts in ahead, or it joined from beside the mouth: snapped back, it would jump; Queue At Gate walks it there)
				const double Past{ FVector::DotProduct(FVector(Transform.GetLocation().X - Place.X, Transform.GetLocation().Y - Place.Y, 0.), Inward) };
				if (Past > 0.) {
					Transform.AddToTranslation(-Inward * FMath::Min(Past, double(Speed) * DeltaTime));
					if (!Velocities.IsEmpty()) {
						FVector& V{ Velocities[i].Value };
						V -= Inward * FMath::Max(0., FVector::DotProduct(V, Inward));
					}
				}
				continue;
			}
			if (!bRestoreSpeeds) continue;

			// Along the lane it's on, whichever way it walks: with the belt it goes faster, against it slower by as much
			FMassMoveTargetFragment* WalkTarget{ MoveTargets.IsEmpty() ? nullptr : &MoveTargets[i] };
			const bool bWalking{ WalkTarget && WalkTarget->GetCurrentAction() == EMassMovementAction::Move };
			const float OwnSpeed{ Movement ? Crowd[i].Personality.GetWalkSpeed(Movement->DefaultDesiredSpeed, Movement->MaxSpeed)
				: Crowd[i].Personality.WalkSpeed };
			FVector Belt;
			UCrowdZoneSubsystem::FBeltLane BeltLane;
			if (!bBelts || !Zones->GetBeltVelocity(Transform.GetLocation(), Belt, ChunkContext.GetEntity(i), &BeltLane)) {
				// Off any belt: walking at its own speed again if it stood on one (also the frame after the last belt went)
				if (bWalking && WalkTarget->DesiredSpeed.Get() <= 0.f && OwnSpeed > 0.f) WalkTarget->DesiredSpeed.Set(OwnSpeed);
				continue;
			}
			const FVector Carried{ Belt * DeltaTime };
			Transform.AddToTranslation(Carried);
			if (!WalkTarget) continue;
			// Escalator etiquette (the same preference its route chose its lane by): standing, the belt alone carries it;
			// otherwise it walks at its own speed, up (or down) the walking side, against or across the belt, or off its end
			if (bWalking) {
				const FCrowdLanePreference Preference{ FCrowdLanePreference::FromPersonality(Crowd[i].Personality, FlowTuning, BeltTuning) };
				const bool bGoingItsWay{ FVector::DotProduct(WalkTarget->Forward, Belt) > 0. };
				const bool bStands{ Preference.StandsOnBelt(BeltLane.bRouteLane, BeltLane.bStanding, bGoingItsWay,
					BeltLane.DistanceToEnd <= BeltTuning.StepOffDistance) };
				if (bStands) WalkTarget->DesiredSpeed.Set(0.f);
				else if (OwnSpeed > 0.f) WalkTarget->DesiredSpeed.Set(OwnSpeed);
				// Keeping to its lane, as people keep to their side of an escalator's steps: avoidance and steering pushed agents
				// sideways and others squeezed into the gap between the lanes and jammed it. Pulled back towards its lane's line
				// beyond LaneKeepBand, and no sideways velocity (nor, standing, any: it doesn't creep into the one ahead). The
				// desired velocity is what the engine's movement makes its velocity next frame; the velocity, what collision and
				// avoidance see now
				if (BeltLane.bRouteLane && bGoingItsWay) {
					Transform.AddToTranslation(CrowdLaneRouting::LaneKeepStep(BeltLane.OffsetFromLane, Belt, BeltTuning.LaneKeepBand,
						BeltTuning.LaneKeepSpeed, DeltaTime));
					const auto KeepToLane{ [bStands, &Belt](FVector& Velocity) {
						Velocity = bStands ? FVector::ZeroVector : CrowdLaneRouting::WithoutAcross(Velocity, Belt);
					} };
					if (!Velocities.IsEmpty()) KeepToLane(Velocities[i].Value);
					if (!DesiredMovements.IsEmpty()) KeepToLane(DesiredMovements[i].DesiredVelocity);
				}
			}
			// Its move target is carried by as much along its path. Walking, the path follower moves the target along the
			// path at the agent's own speed: carried ahead of it (or held back behind it), the agent would turn round
			// towards it and go back and forth on the belt. Standing, it would step back to where it stood
			FMassMoveTargetFragment& MoveTarget{ *WalkTarget };
			if (MoveTarget.GetCurrentAction() == EMassMovementAction::Move) {
				if (!ShortPaths.IsEmpty()) {
					float& Progress{ ShortPaths[i].MoveTargetProgressDistance };
					Progress = FMath::Max(0.f, Progress + float(FVector::DotProduct(Carried, MoveTarget.Forward)));
				}
			}
			else {
				MoveTarget.Center += Carried;
			}
		}
	});
	if (bCount) Zones->CountAgents(Samples);

	// Agents that joined a queue, whose place in it moved, or that were let in: their StateTrees (which tick only when
	// signalled) look at it now
	if (bGates) {
		ToWake.Reset();
		Zones->TakeAgentsToWake(ToWake);
		if (!ToWake.IsEmpty()) {
			if (UMassSignalSubsystem* Signals{ ExecutionContext.GetWorld()->GetSubsystem<UMassSignalSubsystem>() }) {
				Signals->SignalEntitiesDeferred(ExecutionContext, UE::Mass::Signals::StateTreeActivate, ToWake);
			}
		}
	}
}
