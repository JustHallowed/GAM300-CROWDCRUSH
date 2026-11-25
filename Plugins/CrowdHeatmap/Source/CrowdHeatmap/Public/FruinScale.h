// Fruin's levels of service (A free ... F jammed) as densities in people/m², one table per kind of area: walkways, stairways
// (escalators use it too) and queuing areas. Editable (the layout editor's Heatmap panel, saved with the layout); the
// standard values are Fruin's (Pedestrian Planning and Design, 1971), converted from ft²/person.

#pragma once

#include "CoreMinimal.h"
#include "FruinScale.generated.h"

/** The kind of area a density is judged by: each has its own Fruin table */
UENUM()
enum class EFruinAreaType : uint8 {
	Walkway,
	Stairway,
	Queuing
};

/** How many EFruinAreaType values there are (for tables and loops) */
inline constexpr int32 FruinAreaTypeCount = 3;

/** "Walkway", "Stairway", "Queuing": in layout files, the UI and the layout agent (lower case there) */
CROWDHEATMAP_API const TCHAR* GetFruinAreaTypeName(EFruinAreaType Type);

/** The kind of area a GetFruinAreaTypeName name is (case ignored); unset for anything else */
CROWDHEATMAP_API TOptional<EFruinAreaType> FindFruinAreaType(FStringView Name);

/** One Fruin table: the density (people/m²) at which each level from B to F starts; A starts at 0 */
USTRUCT()
struct CROWDHEATMAP_API FFruinScale {
	GENERATED_BODY()

	// Walkway values by default
	UPROPERTY()
	float B = 0.31f;
	UPROPERTY()
	float C = 0.43f;
	UPROPERTY()
	float D = 0.72f;
	UPROPERTY()
	float E = 1.08f;
	UPROPERTY()
	float F = 2.17f;

	/** Levels with a starting density of their own: B to F */
	static constexpr int32 NumThresholds = 5;

	/** The smallest gap kept between two levels' starts (MakeValid), and the lowest B */
	static constexpr float MinStep = 0.01f;

	/** Fruin's standard table for the kind of area */
	static FFruinScale Standard(EFruinAreaType Type);

	/** 'A' (free) to 'F' (jammed) */
	TCHAR GetLevel(float Density) const;

	/** Lowest density of a level ('A' to 'F'): A 0; anything else 0 */
	float GetMinDensity(TCHAR Level) const;

	/**
	 * The level as a number that grows with density: 0 at A's start, 1 at B's, ... 5 at F's, straight lines between, and on
	 * past F (6 at twice F's density). Lets densities of different kinds of area be compared: a cell is at level L or worse
	 * when this is at least L's index (D 3, E 4, F 5).
	 */
	float GetLevelValue(float Density) const;

	/** The start of level B + Index (0: B ... 4: F); null outside 0..4. For tables in the UI */
	float* GetThreshold(int32 Index);
	float GetThreshold(int32 Index) const;

	/** Puts the starts in rising order, each at least MinStep above the one before (B at least MinStep) */
	void MakeValid();

	bool operator==(const FFruinScale& Other) const;
};

/** The three tables, one per EFruinAreaType */
USTRUCT()
struct CROWDHEATMAP_API FFruinScales {
	GENERATED_BODY()

	UPROPERTY()
	FFruinScale Walkway = FFruinScale::Standard(EFruinAreaType::Walkway);

	UPROPERTY()
	FFruinScale Stairway = FFruinScale::Standard(EFruinAreaType::Stairway);

	UPROPERTY()
	FFruinScale Queuing = FFruinScale::Standard(EFruinAreaType::Queuing);

	const FFruinScale& Get(EFruinAreaType Type) const;
	FFruinScale& Get(EFruinAreaType Type);

	/** Every table put in order (FFruinScale::MakeValid) */
	void MakeValid();

	bool operator==(const FFruinScales& Other) const;
};

/** Fruin's standard walkway table, for code with no area type at hand */
namespace FruinLOS {
	/** 'A' (free) to 'F' (jammed) */
	CROWDHEATMAP_API TCHAR GetLevel(float Density);

	/** Lowest density of a level: A 0, B 0.31, C 0.43, D 0.72, E 1.08, F 2.17; 0 for anything else */
	CROWDHEATMAP_API float GetMinDensity(TCHAR Level);

	/** The index of a level letter: A 0 ... F 5; INDEX_NONE for anything else */
	CROWDHEATMAP_API int32 GetLevelIndex(TCHAR Level);

	/** The letter of a FFruinScale::GetLevelValue: 'A' below 1, 'B' from 1 ... 'F' from 5 */
	CROWDHEATMAP_API TCHAR GetLevelFromValue(float LevelValue);

	/** The heatmap's colour of a level (index 0 A ... 5 F, clamped), with the opacity it's drawn at; the UI uses it opaque */
	CROWDHEATMAP_API FColor GetLosColor(int32 LosIndex);

	/** A level letter's colour, opaque (GetLosColor without its opacity); grey for anything but A..F. The report's
	 * pictures and badges use it, so they match the heatmap. */
	CROWDHEATMAP_API FColor GetColor(TCHAR Level);
}
