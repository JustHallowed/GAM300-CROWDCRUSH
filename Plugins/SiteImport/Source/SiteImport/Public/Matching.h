#pragma once

#include "CoreMinimal.h"

namespace SiteImport {
	/** Most rows or columns MatchByLeastCost pairs as well as can be (its work grows as the cube of the larger): more, each row its cheapest. */
	constexpr int32 MaxExactMatchSize = 300;

	/**
	 * Pairs rows with columns, each at most once, by Costs[Row][Column] (every row as long as the first; negative: those two
	 * can't be paired): as many pairs as can be, and of those the least cost in all (the Hungarian method, on a square of
	 * the larger count; a row left unpaired costs more than all the pairs together). Per row, its column or INDEX_NONE.
	 * Over MaxExactMatchSize rows or columns, each row simply takes its cheapest column (two rows may then share one).
	 * Used to give each escalator its own UP / DN label.
	 */
	SITEIMPORT_API TArray<int32> MatchByLeastCost(const TArray<TArray<double>>& Costs);
}
