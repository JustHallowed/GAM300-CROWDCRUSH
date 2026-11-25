// Small helpers shared by the builder and the HTML page (private to CrowdReport).

#pragma once

#include "CoreMinimal.h"

namespace CrowdReportMath {
	/**
	 * A round step (1, 2 or 5 times a power of ten) giving at most about Count steps over Range, never under MinStep:
	 * the journey histogram's bins and the HTML charts' ticks. 1 when Range and MinStep are both 0 or less.
	 */
	inline double GetNiceStep(double Range, int32 Count, double MinStep = 0.0) {
		const double Raw = FMath::Max(Range / FMath::Max(Count, 1), MinStep);
		if (Raw <= 0.0) {
			return 1.0;
		}
		const double Power = FMath::Pow(10.0, FMath::FloorToDouble(FMath::LogX(10.0, Raw)));
		for (const double Step : { 1.0, 2.0, 5.0 }) {
			// Less a hair, so a range of exactly N steps isn't pushed up by rounding
			if (Step * Power >= Raw * (1.0 - 1e-9)) {
				return Step * Power;
			}
		}
		return 10.0 * Power;
	}
}
