#include "CrowdAgentDebugProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdCostDebug.h"
#include "CrowdLaneSettings.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneSubsystem.h"
#include "CrowdCollisionProcessor.h"
#include "CrowdGroundProcessor.h"
#include "CrowdSettingsSubsystem.h"
#include "CrowdPersonalityProfile.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassStateTreeFragments.h"
#include "MassStateTreeSubsystem.h"
#include "StateTreeExecutionContext.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"

namespace CrowdAgentDebug {
#if !UE_BUILD_SHIPPING
	TAutoConsoleVariable<int32> CVarAgentDebug(
		TEXT("crowd.debug.agents"), 0,
		TEXT("Agent debug view. 1 = a ring at each agent's feet in its personality's colour, sized to its personal space. ")
		TEXT("2 = also a label over agents near the camera: personality, current state (Walk, Linger, Retry, ...) and speed."),
		ECVF_Default);
#endif

	// Agents without a personality profile
	const FColor NeutralColor{ 160, 160, 160 };

	// Drawing: the ring just above the floor so it isn't hidden in it, the label above a standing agent's head (cm)
	constexpr double RingLift{ 5. };
	constexpr double LabelHeight{ 220. };
	constexpr int32 RingSegments{ 16 };
	// For an agent whose movement parameters aren't there (cm/s)
	constexpr float FallbackWalkSpeed{ 150.f };
	constexpr float RingThickness{ 4.f };
}

UCrowdAgentDebugProcessor::UCrowdAgentDebugProcessor() : EntityQuery(*this) {
	// Debug drawing and reading StateTree instances happen on the game thread
	bRequiresGameThreadExecution = true;
#if UE_BUILD_SHIPPING
	// Nothing to draw in Shipping: don't put an empty game-thread processor in the Mass graph
	bAutoRegisterWithProcessingPhases = false;
#endif
	// After the agents have moved and their trees have run this frame
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Behavior);
	// Final positions, after the non-overlap push and the wall pull-back
	ExecutionOrder.ExecuteAfter.Add(UCrowdCollisionProcessor::StaticClass()->GetFName());
	ExecutionOrder.ExecuteAfter.Add(UCrowdGroundProcessor::StaticClass()->GetFName());
}

void UCrowdAgentDebugProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassStateTreeInstanceFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddConstSharedRequirement<FMassStateTreeSharedFragment>(EMassFragmentPresence::Optional);
	// Its walking speed limits, as Walk To Destination reads them (for the weights the cost view shows)
	EntityQuery.AddConstSharedRequirement<FMassMovementParameters>(EMassFragmentPresence::Optional);
}

void UCrowdAgentDebugProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
#if !UE_BUILD_SHIPPING
	const int32 Mode{ CrowdAgentDebug::CVarAgentDebug.GetValueOnGameThread() };
	// The cost view's level 2 labels the agents too (with the weights and waits of their routes)
	const bool bCosts{ CrowdCostDebug::Mode() >= 2 };
	if (Mode <= 0 && !bCosts) return;

	UWorld* World{ EntityManager.GetWorld() };
	if (!World) return;

	// Labels for the first MaxLabels agents within LabelDistance of the player's camera. DrawDebugString draws through a
	// player's HUD, so with no player (Simulate) there are no labels at all
	TOptional<FVector> CameraLocation;
	if (const APlayerController* Player{ World->GetFirstPlayerController() }) {
		if (Player->PlayerCameraManager) CameraLocation = Player->PlayerCameraManager->GetCameraLocation();
	}
	const bool bRings{ Mode > 0 };
	const bool bLabels{ (Mode >= 2 || bCosts) && CameraLocation.IsSet() };
	UCrowdZoneSubsystem* Zones{ bCosts ? World->GetSubsystem<UCrowdZoneSubsystem>() : nullptr };
	// Body radius of agents without a personality: the live setting, as UCrowdCollisionProcessor uses
	const UCrowdSettingsSubsystem* Settings{ World->GetSubsystem<UCrowdSettingsSubsystem>() };
	const float DefaultBodyRadius{ (Settings ? Settings->GetSettings() : FCrowdSettings()).PersonalSpace * 100.f };
	int32 LabelsLeft{ MaxLabels };
	UMassStateTreeSubsystem* StateTrees{ World->GetSubsystem<UMassStateTreeSubsystem>() };

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& Context) {
		const auto Crowds{ Context.GetFragmentView<FCrowdAgentFragment>() };
		const auto Transforms{ Context.GetFragmentView<FTransformFragment>() };
		const auto Velocities{ Context.GetFragmentView<FMassVelocityFragment>() };
		const auto TreeInstances{ Context.GetFragmentView<FMassStateTreeInstanceFragment>() };
		const FMassStateTreeSharedFragment* SharedTree{ Context.GetConstSharedFragmentPtr<FMassStateTreeSharedFragment>() };
		const FMassMovementParameters* Movement{ Context.GetConstSharedFragmentPtr<FMassMovementParameters>() };

		for (int32 i{}; i < Context.GetNumEntities(); ++i) {
			const FCrowdAgentFragment& Crowd{ Crowds[i] };
			const FVector Feet{ Transforms[i].GetTransform().GetLocation() };
			const UCrowdPersonalityProfile* Profile{ Crowd.PersonalityProfile.Get() };
			const FColor Color{ Profile ? Profile->DebugColor.ToFColor(true) : CrowdAgentDebug::NeutralColor };

			// Ring the size of its personal space
			const float Radius{ Crowd.Personality.GetPersonalSpace(DefaultBodyRadius) };
			if (bRings) DrawDebugCircle(World, Feet + FVector(0., 0., CrowdAgentDebug::RingLift), Radius, CrowdAgentDebug::RingSegments, Color, false, -1.f, SDPG_World, CrowdAgentDebug::RingThickness, FVector::XAxisVector, FVector::YAxisVector, false);

			if (!bLabels || LabelsLeft <= 0) continue;
			if (FVector::DistSquared(*CameraLocation, Feet) > FMath::Square(LabelDistance)) continue;
			--LabelsLeft;

			// The leaf of the active ST_Crowd states (Walk, Linger, Retry, Waiting for Waypoint, ...)
			FString State{ TEXT("-") };
			if (StateTrees && SharedTree && SharedTree->StateTree && !TreeInstances.IsEmpty()) {
				if (FStateTreeInstanceData* Instance{ StateTrees->GetInstanceData(TreeInstances[i].InstanceHandle) }) {
					FStateTreeReadOnlyExecutionContext TreeContext(StateTrees, SharedTree->StateTree, *Instance);
					const TArray<FName> Active{ TreeContext.GetActiveStateNames() };
					if (!Active.IsEmpty()) State = Active.Last().ToString();
				}
			}

			const float Speed{ Velocities.IsEmpty() ? 0.f : float(Velocities[i].Value.Size2D()) / 100.f };
			FString Label{ FString::Printf(TEXT("%s\n%s  %.1f m/s"),
				Profile ? *Profile->GetDisplayName() : TEXT("(no personality)"), *State, Speed) };
			if (Zones) {
				// Its walking speed as Walk To Destination works it out (the weights depend on it)
				const float WalkSpeed{ Movement ? Crowd.Personality.GetWalkSpeed(Movement->DefaultDesiredSpeed, Movement->MaxSpeed) : Crowd.Personality.GetWalkSpeed(CrowdAgentDebug::FallbackWalkSpeed, CrowdAgentDebug::FallbackWalkSpeed) };
				const FCrowdRoutePreference Preference{ FCrowdRoutePreference::FromAgent(Crowd, WalkSpeed, UCrowdLaneSettings::Get()) };
				Label += TEXT("\n") + Zones->DescribeRouteCosts(Context.GetEntity(i), Feet, Preference);
			}
			// Duration 0: shown for one frame (-1 would keep it forever)
			DrawDebugString(World, Feet + FVector(0., 0., CrowdAgentDebug::LabelHeight), Label, nullptr, Color, 0.f, true, 1.f);
		}
	});
#endif
}
