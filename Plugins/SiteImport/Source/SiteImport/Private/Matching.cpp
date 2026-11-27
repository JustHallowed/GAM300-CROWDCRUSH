#include "Matching.h"

namespace SiteImport {
	namespace {
		/** Each row its cheapest column it can be paired with (MatchByLeastCost over MaxExactMatchSize) */
		TArray<int32> MatchEachRowCheapest(const TArray<TArray<double>>& Costs, int32 Columns) {
			TArray<int32> Matched;
			Matched.Init(INDEX_NONE, Costs.Num());
			for (int32 Row = 0; Row < Costs.Num(); ++Row) {
				double Cheapest = TNumericLimits<double>::Max();
				for (int32 Column = 0; Column < Columns; ++Column) {
					if (Costs[Row][Column] >= 0.0 && Costs[Row][Column] < Cheapest) {
						Cheapest = Costs[Row][Column];
						Matched[Row] = Column;
					}
				}
			}
			return Matched;
		}
	}

	TArray<int32> MatchByLeastCostInGroups(int32 NumRows, int32 NumColumns, TConstArrayView<FMatchCandidate> Candidates) {
		TArray<int32> Matched;
		Matched.Init(INDEX_NONE, NumRows);
		// Groups by union-find: rows are nodes 0 .. NumRows - 1, columns NumRows onwards
		TArray<int32> Parent;
		Parent.SetNumUninitialized(NumRows + NumColumns);
		for (int32 Node = 0; Node < Parent.Num(); ++Node) {
			Parent[Node] = Node;
		}
		auto FindRoot = [&Parent](int32 Node) {
			while (Parent[Node] != Node) {
				Parent[Node] = Parent[Parent[Node]];
				Node = Parent[Node];
			}
			return Node;
		};
		for (const FMatchCandidate& Candidate : Candidates) {
			check(Candidate.RowIndex >= 0 && Candidate.RowIndex < NumRows && Candidate.ColumnIndex >= 0 && Candidate.ColumnIndex < NumColumns);
			const int32 RowRoot = FindRoot(Candidate.RowIndex);
			const int32 ColumnRoot = FindRoot(NumRows + Candidate.ColumnIndex);
			if (RowRoot != ColumnRoot) {
				Parent[ColumnRoot] = RowRoot;
			}
		}
		TMap<int32, TArray<const FMatchCandidate*>> CandidatesByGroup;
		for (const FMatchCandidate& Candidate : Candidates) {
			CandidatesByGroup.FindOrAdd(FindRoot(Candidate.RowIndex)).Add(&Candidate);
		}
		for (const TPair<int32, TArray<const FMatchCandidate*>>& Group : CandidatesByGroup) {
			// The group's rows and columns in the order first met, and its cost table (-1: not a candidate)
			TArray<int32> GroupRowIndices;
			TArray<int32> GroupColumnIndices;
			for (const FMatchCandidate* Candidate : Group.Value) {
				GroupRowIndices.AddUnique(Candidate->RowIndex);
				GroupColumnIndices.AddUnique(Candidate->ColumnIndex);
			}
			TArray<TArray<double>> Costs;
			Costs.SetNum(GroupRowIndices.Num());
			for (TArray<double>& Row : Costs) {
				Row.Init(-1.0, GroupColumnIndices.Num());
			}
			for (const FMatchCandidate* Candidate : Group.Value) {
				Costs[GroupRowIndices.IndexOfByKey(Candidate->RowIndex)][GroupColumnIndices.IndexOfByKey(Candidate->ColumnIndex)] = Candidate->Cost;
			}
			const TArray<int32> MatchedColumns = MatchByLeastCost(Costs);
			for (int32 Row = 0; Row < GroupRowIndices.Num(); ++Row) {
				if (GroupColumnIndices.IsValidIndex(MatchedColumns[Row])) {
					Matched[GroupRowIndices[Row]] = GroupColumnIndices[MatchedColumns[Row]];
				}
			}
		}
		return Matched;
	}

	TArray<int32> MatchByLeastCost(const TArray<TArray<double>>& Costs) {
		const int32 Rows = Costs.Num();
		const int32 Columns = Rows > 0 ? Costs[0].Num() : 0;
		TArray<int32> Matched;
		Matched.Init(INDEX_NONE, Rows);
		if (Rows == 0 || Columns == 0) {
			return Matched;
		}
		if (Rows > MaxExactMatchSize || Columns > MaxExactMatchSize) {
			return MatchEachRowCheapest(Costs, Columns);
		}
		// Leaving a row unpaired (pairing it with a padded column, or one it can't be paired with) costs more than every
		// possible pair together, so the most pairs come first
		double UnpairedCost = 1.0;
		for (const TArray<double>& Row : Costs) {
			for (const double Cost : Row) {
				UnpairedCost += FMath::Max(Cost, 0.0);
			}
		}
		const int32 Size = FMath::Max(Rows, Columns);
		auto CostAt = [&](int32 Row, int32 Column) {	// 1-based, padded to Size
			return Row <= Rows && Column <= Columns && Costs[Row - 1][Column - 1] >= 0.0 ? Costs[Row - 1][Column - 1] : UnpairedCost;
		};
		// The Hungarian method with potentials (RowPotential, ColumnPotential), adding one row at a time along the
		// cheapest augmenting path. ColumnRow[Column]: the row paired with it (0: none; column 0 is the start)
		TArray<double> RowPotential, ColumnPotential, MinSlack;
		TArray<int32> ColumnRow, PathFrom;
		TArray<bool> bOnPath;
		RowPotential.Init(0.0, Size + 1);
		ColumnPotential.Init(0.0, Size + 1);
		ColumnRow.Init(0, Size + 1);
		PathFrom.Init(0, Size + 1);
		for (int32 NewRow = 1; NewRow <= Size; ++NewRow) {
			ColumnRow[0] = NewRow;
			int32 Column = 0;
			MinSlack.Init(TNumericLimits<double>::Max(), Size + 1);
			bOnPath.Init(false, Size + 1);
			do {
				bOnPath[Column] = true;
				const int32 Row = ColumnRow[Column];
				double Delta = TNumericLimits<double>::Max();
				int32 NextColumn = 0;
				for (int32 Other = 1; Other <= Size; ++Other) {
					if (!bOnPath[Other]) {
						const double Slack = CostAt(Row, Other) - RowPotential[Row] - ColumnPotential[Other];
						if (Slack < MinSlack[Other]) {
							MinSlack[Other] = Slack;
							PathFrom[Other] = Column;
						}
						if (MinSlack[Other] < Delta) {
							Delta = MinSlack[Other];
							NextColumn = Other;
						}
					}
				}
				for (int32 Other = 0; Other <= Size; ++Other) {
					if (bOnPath[Other]) {
						RowPotential[ColumnRow[Other]] += Delta;
						ColumnPotential[Other] -= Delta;
					} else {
						MinSlack[Other] -= Delta;
					}
				}
				Column = NextColumn;
			} while (ColumnRow[Column] != 0);
			// Flip the pairs along the path back to its start
			do {
				const int32 Previous = PathFrom[Column];
				ColumnRow[Column] = ColumnRow[Previous];
				Column = Previous;
			} while (Column != 0);
		}
		for (int32 Column = 1; Column <= Columns; ++Column) {
			const int32 Row = ColumnRow[Column];
			if (Row >= 1 && Row <= Rows && Costs[Row - 1][Column - 1] >= 0.0) {
				Matched[Row - 1] = Column - 1;
			}
		}
		return Matched;
	}
}
