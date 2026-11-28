#pragma once

#include "CoreMinimal.h"

/**
 * How crowded the floor is: people per m² in cells of a grid, from where the agents were at one moment (smart pathing,
 * FCrowdAgentCostFilter: a crowd slows walking and is uncomfortable to walk through, so the agents' paths avoid one where there
 * is another way). Pure data, built from positions (Build), read by the path searches without a lock: it is never changed once
 * made, a new one replaces it (UCrowdDensitySubsystem).
 *
 * Each agent is spread over the four cells round it (bilinear, like ADensityHeatmap), so a density doesn't jump as an agent
 * walks across a cell's edge (the splat is the heatmap's, but CrowdSim may not depend on CrowdHeatmap, so it is its own: ADensityHeatmap's
 * and FDensityProbe's change with it). Floors are separate: a cell is also a floor (FloorOf), so a concourse isn't crowded by the
 * platform under it. Cells nobody is in or near aren't stored. An agent counts in its own cell too: a lone one reads about 0.25 people
 * per m² where it stands (200 cm cells), a small, uniform bias that is accepted, not corrected.
 */
struct CROWDSIM_API FCrowdDensityField {
	// A cell is this wide and deep (cm), and a floor this high (cm)
	float CellCm{ 200.f };
	float FloorHeightCm{ 300.f };
	// People per m² in each cell (x, y, floor)
	TMap<FIntVector, float> People;

	// The density (people per m²) in the cell Location is in; 0 where nobody is near
	float DensityAt(const FVector& Location) const;

	// How much of DensityAt(Position) is an agent standing at Position itself (people per m²): its own bilinear share in the cell it stands in (an agent
	// counts in the cells round it, so a lone one reads about a quarter of a person per m² at 200 cm cells). Subtract it to judge a place the agent is in
	float OwnShareAt(const FVector& Position) const;

	// Whether nobody is anywhere
	bool IsEmpty() const { return People.IsEmpty(); }

	// Counting (UCrowdDensityProcessor): Count adds one agent to People as a share of a person per cell, ToPerSquareMetre then turns
	// people per cell into people per m² (once, when all are counted)
	void Count(const FVector& Position);
	void ToPerSquareMetre();

	// The floor a height is in. Floors are centred on multiples of FloorHeightCm, so the ground at 0 is the middle of floor 0 and a
	// few cm either way (an agent's height against a navmesh polygon's) never changes it; one shared rule for Count and DensityAt
	static int32 FloorOf(double Z, double FloorHeightCm);

	// The field for agents at Positions (Count for each, then ToPerSquareMetre)
	static TSharedRef<FCrowdDensityField> Build(TConstArrayView<FVector> Positions, float CellCm, float FloorHeightCm);
};
