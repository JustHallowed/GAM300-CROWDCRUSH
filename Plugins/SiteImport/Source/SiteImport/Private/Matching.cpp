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
