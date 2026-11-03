#include "CrowdCollisionProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdSettingsSubsystem.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassEntityManager.h"
#include "MassExecutionContext.h"
#include "MassNavigationSubsystem.h"

UCrowdCollisionProcessor::UCrowdCollisionProcessor() : EntityQuery(*this) {
	// After the engine's Movement group has moved everyone and the obstacle grid has been updated to match
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	ExecutionOrder.ExecuteAfter.Add(TEXT("MassNavigationObstacleGridProcessor"));
}

void UCrowdCollisionProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddSubsystemRequirement<UMassNavigationSubsystem>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddSubsystemRequirement<UCrowdSettingsSubsystem>(EMassFragmentAccess::ReadOnly);
}

void UCrowdCollisionProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	// Neighbours are searched with last frame's largest radius; this frame's is measured as agents are visited
	const float SearchRadius{ LargestBodyRadius };
	LargestBodyRadius = 0.f;

	EntityQuery.ForEachEntityChunk(ExecutionContext, [this, &EntityManager, SearchRadius](FMassExecutionContext& ChunkContext) {
			const FNavigationObstacleHashGrid2D& Grid{ ChunkContext.GetSubsystemChecked<UMassNavigationSubsystem>().GetObstacleGrid() };

			// Live PersonalSpace setting, m to cm: the body radius of agents whose personality doesn't set one
			const UCrowdSettingsSubsystem* SettingsSubsystem{ ChunkContext.GetSubsystem<UCrowdSettingsSubsystem>() };
			const float DefaultBodyRadius{ (SettingsSubsystem ? SettingsSubsystem->GetSettings() : FCrowdSettings()).PersonalSpace * 100.f };
			const auto RadiusOf = [DefaultBodyRadius](const FCrowdAgentFragment& Crowd) {
				return Crowd.Personality.GetPersonalSpace(DefaultBodyRadius);
			};
			// Largest radius a neighbour can have, so the grid query finds every agent that can touch this one
			const float MaxBodyRadius{ FMath::Max(DefaultBodyRadius, SearchRadius) };
			const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };
			const auto Crowds{ ChunkContext.GetFragmentView<FCrowdAgentFragment>() };

			TArray<FMassNavigationObstacleItem, TInlineAllocator<32>> Neighbours;

			for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
				const FMassEntityHandle Entity{ ChunkContext.GetEntity(i) };
				FTransform& Transform{ Transforms[i].GetMutableTransform() };
				const float BodyRadius{ RadiusOf(Crowds[i]) };
				LargestBodyRadius = FMath::Max(LargestBodyRadius, BodyRadius);
				// Two agents touch at the sum of their body radii
				const FVector Location{ Transform.GetLocation() };
				const FVector QueryExtent{ BodyRadius + MaxBodyRadius, BodyRadius + MaxBodyRadius, 0.f };
				Neighbours.Reset();
				Grid.Query(FBox(Location - QueryExtent, Location + QueryExtent), Neighbours);

				for (const FMassNavigationObstacleItem& Item : Neighbours) {
					// Each pair is resolved once, by the agent with the lower index, pushing both by half
					if (Item.Entity.Index <= Entity.Index || !EntityManager.IsEntityValid(Item.Entity)) continue;

					FTransformFragment* OtherTransform{ EntityManager.GetFragmentDataPtr<FTransformFragment>(Item.Entity) };
					if (!OtherTransform) continue;
					const FCrowdAgentFragment* OtherCrowd{ EntityManager.GetFragmentDataPtr<FCrowdAgentFragment>(Item.Entity) };
					const float OtherRadius{ OtherCrowd ? RadiusOf(*OtherCrowd) : DefaultBodyRadius };

					const FVector MyLocation{ Transform.GetLocation() };
					const FVector OtherLocation{ OtherTransform->GetTransform().GetLocation() };
					if (FMath::Abs(OtherLocation.Z - MyLocation.Z) > MaxHeightDifference) continue;

					FVector Apart{ MyLocation - OtherLocation };
					Apart.Z = 0.;
					const double MinDistance{ double(BodyRadius) + OtherRadius };
					const double DistanceSquared{ Apart.SizeSquared() };
					if (DistanceSquared >= FMath::Square(MinDistance)) continue;

					// Exactly on top of each other: pick a direction that differs per pair
					const double Distance{ FMath::Sqrt(DistanceSquared) };
					const FVector Direction{ Distance > UE_KINDA_SMALL_NUMBER ? Apart / Distance
						: FVector(FMath::Cos(double(Entity.Index)), FMath::Sin(double(Entity.Index)), 0.) };

					const double Push{ FMath::Min(0.5 * (MinDistance - Distance), double(MaxPushPerFrame)) };
					Transform.AddToTranslation(Direction * Push);
					OtherTransform->GetMutableTransform().AddToTranslation(-Direction * Push);
				}
			}
		});
}
