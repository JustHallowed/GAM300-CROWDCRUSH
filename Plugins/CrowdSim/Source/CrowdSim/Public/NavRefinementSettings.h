#pragma once

#include "CoreMinimal.h"

/** What UNavRefinementSubsystem enforces. Edited as a copy (e.g. in the settings panel) and applied in one go. */
struct FNavRefinementSettings
{
	/** Slopes steeper than this (degrees from flat) are blocked. */
	float MaxSlopeDegrees{ 45.f };

	/** Distance (cm) agents keep from obstacles whose category has no value of its own. */
	float DefaultTolerance{ 50.f };

	/** Category -> distance (cm), only for the categories that differ from the default. */
	TMap<FName, float> CategoryTolerance;

	/** The largest tolerance (cm) the settings panel and the layout agent offer. */
	static constexpr float MaxTolerance{ 500.f };

	bool operator==(const FNavRefinementSettings& other) const {
		return FMath::IsNearlyEqual(MaxSlopeDegrees, other.MaxSlopeDegrees)
			&& FMath::IsNearlyEqual(DefaultTolerance, other.DefaultTolerance)
			&& CategoryTolerance.OrderIndependentCompareEqual(other.CategoryTolerance);
	}
	bool operator!=(const FNavRefinementSettings& other) const { return !(*this == other); }
};