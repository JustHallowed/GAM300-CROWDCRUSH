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
	 * Gives each escalator its own UP / DN label.
	 */
	SITEIMPORT_API TArray<int32> MatchByLeastCost(const TArray<TArray<double>>& Costs);

	/** A row and a column that may be paired (MatchByLeastCostInGroups), and what pairing them costs */
	struct FMatchCandidate {
		int32 RowIndex = INDEX_NONE;
		int32 ColumnIndex = INDEX_NONE;
		double Cost = 0.0;
	};

	/**
	 * MatchByLeastCost for few possible pairs among many rows and columns: on each group of rows and columns linked by
	 * Candidates (a few labels side by side and their marks), so each cost table stays small however many there are. Rows
	 * 0 .. NumRows - 1, columns 0 .. NumColumns - 1; a pair not among the candidates can't be made. Per row, its column or
	 * INDEX_NONE. Gives each label its own mark or rectangle (6d).
	 */
	SITEIMPORT_API TArray<int32> MatchByLeastCostInGroups(int32 NumRows, int32 NumColumns, TConstArrayView<FMatchCandidate> Candidates);
}
