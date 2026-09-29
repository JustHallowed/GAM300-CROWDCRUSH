#include "CrowdCollisionProcessor.h"
#include "CrowdAgentFragment.h"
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
	EntityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddSubsystemRequirement<UMassNavigationSubsystem>(EMassFragmentAccess::ReadOnly);
}

void UCrowdCollisionProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	EntityQuery.ForEachEntityChunk(ExecutionContext, [this, &EntityManager](FMassExecutionContext& ChunkContext) {
			const FNavigationObstacleHashGrid2D& Grid{ ChunkContext.GetSubsystemChecked<UMassNavigationSubsystem>().GetObstacleGrid() };
			const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };
			const auto Radii{ ChunkContext.GetFragmentView<FAgentRadiusFragment>() };

			TArray<FMassNavigationObstacleItem, TInlineAllocator<32>> Neighbours;

			for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
				const FMassEntityHandle Entity{ ChunkContext.GetEntity(i) };
				FTransform& Transform{ Transforms[i].GetMutableTransform() };
				const float BodyRadius{ Radii[i].Radius * BodyRadiusScale };

				// Neighbours can be up to the same size, so look two body radii around this agent
				const FVector Location{ Transform.GetLocation() };
				const FVector QueryExtent{ 2.f * BodyRadius, 2.f * BodyRadius, 0.f };
				Neighbours.Reset();
				Grid.Query(FBox(Location - QueryExtent, Location + QueryExtent), Neighbours);

				for (const FMassNavigationObstacleItem& Item : Neighbours) {
					// Each pair is resolved once, by the agent with the lower index, pushing both by half
					if (Item.Entity.Index <= Entity.Index || !EntityManager.IsEntityValid(Item.Entity)) continue;

					FTransformFragment* OtherTransform{ EntityManager.GetFragmentDataPtr<FTransformFragment>(Item.Entity) };
					const FAgentRadiusFragment* OtherRadius{ EntityManager.GetFragmentDataPtr<FAgentRadiusFragment>(Item.Entity) };
					if (!OtherTransform || !OtherRadius) continue;

					const FVector MyLocation{ Transform.GetLocation() };
					const FVector OtherLocation{ OtherTransform->GetTransform().GetLocation() };
					if (FMath::Abs(OtherLocation.Z - MyLocation.Z) > MaxHeightDifference) continue;

					FVector Apart{ MyLocation - OtherLocation };
					Apart.Z = 0.;
					const double MinDistance{ BodyRadius + OtherRadius->Radius * BodyRadiusScale };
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
