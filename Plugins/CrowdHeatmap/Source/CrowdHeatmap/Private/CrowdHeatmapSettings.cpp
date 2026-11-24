#include "CrowdHeatmapSettings.h"
#include "FruinScale.h"

TCHAR GetCongestionLetter(ECongestionLevel Level) {
	switch (Level) {
	case ECongestionLevel::D: return TEXT('D');
	case ECongestionLevel::E: return TEXT('E');
	case ECongestionLevel::F: return TEXT('F');
	default:                  return 0;
	}
}

float GetCongestionThreshold(ECongestionLevel Level) {
	const TCHAR Letter = GetCongestionLetter(Level);
	return Letter ? float(FruinLOS::GetLevelIndex(Letter)) : TNumericLimits<float>::Max();
}

FString GetCongestionLevelName(ECongestionLevel Level) {
	const TCHAR Letter = GetCongestionLetter(Level);
	return Letter ? FString::Chr(Letter) : FString(TEXT("Off"));
}
