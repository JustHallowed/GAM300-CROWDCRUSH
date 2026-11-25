#include "FruinScale.h"

namespace {
	constexpr TCHAR LevelLetters[] = { TEXT('A'), TEXT('B'), TEXT('C'), TEXT('D'), TEXT('E'), TEXT('F') };

	// Fruin's tables in people/m² (his area per person in ft², inverted): the start of B, C, D, E, F
	FFruinScale MakeScale(float B, float C, float D, float E, float F) {
		FFruinScale Scale;
		Scale.B = B;
		Scale.C = C;
		Scale.D = D;
		Scale.E = E;
		Scale.F = F;
		return Scale;
	}
}

const TCHAR* GetFruinAreaTypeName(EFruinAreaType Type) {
	switch (Type) {
	case EFruinAreaType::Stairway: return TEXT("Stairway");
	case EFruinAreaType::Queuing:  return TEXT("Queuing");
	default:                       return TEXT("Walkway");
	}
}

TOptional<EFruinAreaType> FindFruinAreaType(FStringView Name) {
	for (int32 Index = 0; Index < FruinAreaTypeCount; ++Index) {
		if (Name.Equals(GetFruinAreaTypeName(EFruinAreaType(Index)), ESearchCase::IgnoreCase)) {
			return EFruinAreaType(Index);
		}
	}
	return {};
}

FFruinScale FFruinScale::Standard(EFruinAreaType Type) {
	switch (Type) {
	case EFruinAreaType::Stairway: return MakeScale(0.54f, 0.72f, 1.08f, 1.54f, 2.70f);	// 20, 15, 10, 7, 4 ft²
	case EFruinAreaType::Queuing:  return MakeScale(0.83f, 1.08f, 1.54f, 3.59f, 5.38f);	// 13, 10, 7, 3, 2 ft²
	default:                       return MakeScale(0.31f, 0.43f, 0.72f, 1.08f, 2.17f);	// 35, 25, 15, 10, 5 ft²
	}
}

float* FFruinScale::GetThreshold(int32 Index) {
	switch (Index) {
	case 0: return &B;
	case 1: return &C;
	case 2: return &D;
	case 3: return &E;
	case 4: return &F;
	default: return nullptr;
	}
}

float FFruinScale::GetThreshold(int32 Index) const {
	const float* Threshold = const_cast<FFruinScale*>(this)->GetThreshold(Index);
	return Threshold ? *Threshold : 0.f;
}

TCHAR FFruinScale::GetLevel(float Density) const {
	for (int32 Index = NumThresholds - 1; Index >= 0; --Index) {
		if (Density >= GetThreshold(Index)) {
			return LevelLetters[Index + 1];
		}
	}
	return LevelLetters[0];
}

float FFruinScale::GetMinDensity(TCHAR Level) const {
	const int32 Index = FruinLOS::GetLevelIndex(Level);
	return Index > 0 ? GetThreshold(Index - 1) : 0.f;
}

float FFruinScale::GetLevelValue(float Density) const {
	if (Density <= 0.f) {
		return 0.f;
	}
	if (Density >= F) {
		return NumThresholds + (Density - F) / FMath::Max(F, MinStep);
	}
	float Start = 0.f;	// The start of the level Density is in (A: 0)
	for (int32 Index = 0; Index < NumThresholds; ++Index) {
		const float Next = GetThreshold(Index);
		if (Density < Next) {
			return Index + (Density - Start) / FMath::Max(Next - Start, UE_SMALL_NUMBER);
		}
		Start = Next;
	}
	return NumThresholds;	// Not reached: Density >= F returned above
}

void FFruinScale::MakeValid() {
	float Previous = 0.f;
	for (int32 Index = 0; Index < NumThresholds; ++Index) {
		float& Threshold = *GetThreshold(Index);
		Threshold = FMath::Max(Threshold, Previous + MinStep);
		Previous = Threshold;
	}
}

bool FFruinScale::operator==(const FFruinScale& Other) const {
	return B == Other.B && C == Other.C && D == Other.D && E == Other.E && F == Other.F;
}

const FFruinScale& FFruinScales::Get(EFruinAreaType Type) const {
	switch (Type) {
	case EFruinAreaType::Stairway: return Stairway;
	case EFruinAreaType::Queuing:  return Queuing;
	default:                       return Walkway;
	}
}

FFruinScale& FFruinScales::Get(EFruinAreaType Type) {
	return const_cast<FFruinScale&>(static_cast<const FFruinScales*>(this)->Get(Type));
}

void FFruinScales::MakeValid() {
	Walkway.MakeValid();
	Stairway.MakeValid();
	Queuing.MakeValid();
}

bool FFruinScales::operator==(const FFruinScales& Other) const {
	return Walkway == Other.Walkway && Stairway == Other.Stairway && Queuing == Other.Queuing;
}

namespace FruinLOS {
	TCHAR GetLevel(float Density) {
		return FFruinScale::Standard(EFruinAreaType::Walkway).GetLevel(Density);
	}

	float GetMinDensity(TCHAR Level) {
		return FFruinScale::Standard(EFruinAreaType::Walkway).GetMinDensity(Level);
	}

	int32 GetLevelIndex(TCHAR Level) {
		for (int32 Index = 0; Index < int32(UE_ARRAY_COUNT(LevelLetters)); ++Index) {
			if (LevelLetters[Index] == Level) {
				return Index;
			}
		}
		return INDEX_NONE;
	}

	FColor GetLosColor(int32 LosIndex) {
		static const FColor Colors[] = {
			FColor(0, 170, 60, 110),	// A
			FColor(120, 200, 40, 140),	// B
			FColor(240, 220, 0, 170),	// C
			FColor(255, 140, 0, 190),	// D
			FColor(230, 30, 20, 210),	// E
			FColor(150, 0, 120, 230),	// F
		};
		return Colors[FMath::Clamp(LosIndex, 0, int32(UE_ARRAY_COUNT(Colors)) - 1)];
	}

	FColor GetColor(TCHAR Level) {
		const int32 Index = GetLevelIndex(Level);
		if (Index == INDEX_NONE) {
			return FColor(128, 128, 128);
		}
		FColor Color = GetLosColor(Index);
		Color.A = 255;
		return Color;
	}

	TCHAR GetLevelFromValue(float LevelValue) {
		const int32 Index = FMath::Clamp(FMath::FloorToInt(LevelValue), 0, int32(UE_ARRAY_COUNT(LevelLetters)) - 1);
		return LevelLetters[Index];
	}
}
