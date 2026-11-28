#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"

class AActor;
class UNavigationSystemV1;
class UWorld;
struct FCrowdRoutePreference;
struct FCrowdRouteChoiceTuning;

/**
 * Choosing among equivalent destinations (smart pathing): a SET step sends an agent to one member of a set of waypoints (any of the
 * gantries, any of the exits). It used to be any of them at random; now the agent weighs the few nearest by what getting there costs
 * it, as its path search does (time, queues, climbing, crowds, by its personality), so it goes to the one that costs it least and a
 * queue at one sends it to another. Members that cost about the same are the same to it (DestinationTolerance): it takes one of those
 * at random, from its own stream, so a crowd still spreads over them.
 *
 * The weighing is pure numbers (NearestCandidates, PickByCost, tested with explicit values); ChooseWaypoint is the glue that finds the
 * costs, one path search per candidate (one filter for all) and no route, claim or corridor. Its notes: the candidates are the nearest
 * by straight line (height counted), found before any cost is known, so one behind a wall can take a place of one that is reachable
 * (DestinationCandidates); a destination it can't get to all the way is no candidate; and it is weighed with the agent's last decision
 * seed (the misjudging of zones, how defiant it is), while the walk after it has the next one, so the two can differ a little.
 */
namespace CrowdDestinationChoice {
	// How far apart two places are for picking the nearest destinations: the straight line with the height difference counted
	// HeightFactor times (a destination a level up is further than one beside it), squared. Three multiplications
	CROWDSIM_API double WeighedDistanceSquared(const FVector& A, const FVector& B, double HeightFactor);

	// The indices of the (at most) MaxCandidates smallest of DistancesSquared, nearest first: an agent knows the few that are near
	CROWDSIM_API TArray<int32> NearestCandidates(TConstArrayView<double> DistancesSquared, int32 MaxCandidates);

	// The index of the destination picked from their Costs (negative: not reachable): every one that costs at most the cheapest times
	// (1 + ToleranceShare) plus ToleranceSlack is as good as another, and Unit (0..1, from the agent's stream) picks among those.
	// INDEX_NONE if none can be reached
	CROWDSIM_API int32 PickByCost(TConstArrayView<double> Costs, double ToleranceShare, double ToleranceSlack, double Unit);

	// The member of Members an agent at Start picks (null if none can be reached, or there is nothing to weigh: fewer than two
	// members, or smart pathing off): the nearest candidates by what a path to each costs it. Draws once from Random when it weighs,
	// not otherwise (so a caller that falls back to a random pick draws once or twice in all). Entity is the agent (the zones it
	// already heads into don't count it as part of their queue)
	CROWDSIM_API AActor* ChooseWaypoint(UWorld& World, UNavigationSystemV1& NavSys, TConstArrayView<AActor*> Members, const FVector& Start,
		float AgentRadius, float AgentHeight, FMassEntityHandle Entity, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning, const FRandomStream& Random);
}
