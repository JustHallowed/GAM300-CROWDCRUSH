#include "CrowdDestinationChoice.h"
#include "BaseControllerProcessor.h"
#include "CrowdLaneTuning.h"
#include "CrowdRoutePreference.h"
#include "GameFramework/Actor.h"
#include "Algo/Sort.h"
#include "NavigationSystem.h"

namespace CrowdDestinationChoice {
	double WeighedDistanceSquared(const FVector& A, const FVector& B, double HeightFactor) {
		const double Dx{ A.X - B.X }, Dy{ A.Y - B.Y }, Dz{ (A.Z - B.Z) * FMath::Max(HeightFactor, 1.) };
		return Dx * Dx + Dy * Dy + Dz * Dz;
	}

	TArray<int32> NearestCandidates(TConstArrayView<double> DistancesSquared, int32 MaxCandidates) {
		TArray<int32> Indices;
		Indices.Reserve(DistancesSquared.Num());
		for (int32 i{}; i < DistancesSquared.Num(); ++i) Indices.Add(i);
		// Ties by index: the same members in the same order whatever the sort
		Algo::Sort(Indices, [&DistancesSquared](int32 A, int32 B) {
			return DistancesSquared[A] != DistancesSquared[B] ? DistancesSquared[A] < DistancesSquared[B] : A < B;
		});
		if (Indices.Num() > MaxCandidates) Indices.SetNum(FMath::Max(MaxCandidates, 0));
		return Indices;
	}

	int32 PickByCost(TConstArrayView<double> Costs, double ToleranceShare, double ToleranceSlack, double Unit) {
		double Cheapest{ TNumericLimits<double>::Max() };
		for (const double Cost : Costs) {
			if (Cost >= 0.) Cheapest = FMath::Min(Cheapest, Cost);
		}
		if (Cheapest == TNumericLimits<double>::Max()) return INDEX_NONE;
		const double Limit{ Cheapest * (1. + FMath::Max(ToleranceShare, 0.)) + FMath::Max(ToleranceSlack, 0.) };
		TArray<int32, TInlineAllocator<8>> Equal;
		for (int32 i{}; i < Costs.Num(); ++i) {
			if (Costs[i] >= 0. && Costs[i] <= Limit) Equal.Add(i);
		}
		return Equal[FMath::Clamp(int32(FMath::Clamp(Unit, 0., 1.) * double(Equal.Num())), 0, Equal.Num() - 1)];
	}

	AActor* ChooseWaypoint(UWorld& World, UNavigationSystemV1& NavSys, TConstArrayView<AActor*> Members, const FVector& Start,
		float AgentRadius, float AgentHeight, FMassEntityHandle Entity, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning, const FRandomStream& Random) {
		if (!Tuning.bEnabled || Members.Num() < 2) return nullptr;
		// One draw whenever it weighs, whatever the costs come to: the agent's stream moves on the same way for a replay
		const double Unit{ double(Random.FRand()) };

		// A member that is gone (destroyed, pending kill) is not one
		TArray<double, TInlineAllocator<16>> Distances;
		for (const AActor* Member : Members) Distances.Add(IsValid(Member) ? WeighedDistanceSquared(Member->GetActorLocation(), Start, double(Tuning.DestinationHeightFactor)) : TNumericLimits<double>::Max());
		TArray<int32> Candidates{ NearestCandidates(Distances, FMath::Max(Tuning.DestinationCandidates, 1)) };
		Candidates.RemoveAll([&Members](int32 Index) { return !IsValid(Members[Index]); });

		TArray<FVector, TInlineAllocator<8>> Ends;
		for (const int32 Index : Candidates) Ends.Add(Members[Index]->GetActorLocation());
		TArray<double> Costs;
		UBaseControllerProcessor::EstimatePathCosts(World, NavSys, Start, Ends, AgentRadius, AgentHeight, Entity, Preference, Costs);
		const int32 Picked{ PickByCost(Costs, double(Tuning.DestinationToleranceShare), double(Tuning.DestinationToleranceSlackCm), Unit) };
		return Picked == INDEX_NONE ? nullptr : Members[Candidates[Picked]];
	}
}
