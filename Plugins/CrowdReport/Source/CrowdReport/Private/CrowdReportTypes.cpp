#include "CrowdReportTypes.h"
#include "CrowdHeatmapSettings.h"
#include "CrowdReportSettings.h"

FString GetCrowdAreaTypeName(ECrowdAreaType Type) {
	switch (Type) {
	case ECrowdAreaType::Circulation: return TEXT("Circulation area");
	case ECrowdAreaType::Waiting:     return TEXT("Waiting area");
	case ECrowdAreaType::Staircase:   return TEXT("Staircase");
	case ECrowdAreaType::Escalator:   return TEXT("Escalator");
	case ECrowdAreaType::Lift:        return TEXT("Lift");
	default:                          return TEXT("Unknown");
	}
}

ECrowdAreaType GetCrowdAreaType(EFruinAreaType Type) {
	switch (Type) {
	case EFruinAreaType::Queuing:  return ECrowdAreaType::Waiting;
	case EFruinAreaType::Stairway: return ECrowdAreaType::Staircase;
	default:                       return ECrowdAreaType::Circulation;
	}
}

TCHAR FCrowdLOSTable::GetLevel(float Density) const {
	if (Density >= MinF) return 'F';
	if (Density >= MinE) return 'E';
	if (Density >= MinD) return 'D';
	if (Density >= MinC) return 'C';
	if (Density >= MinB) return 'B';
	return 'A';
}

float FCrowdLOSTable::GetMinDensity(TCHAR Level) const {
	switch (Level) {
	case 'B': return MinB;
	case 'C': return MinC;
	case 'D': return MinD;
	case 'E': return MinE;
	case 'F': return MinF;
	default:  return 0.f;
	}
}

namespace {
	FCrowdLOSTable MakeTable(float B, float C, float D, float E, float F) {
		FCrowdLOSTable Table;
		Table.MinB = B;
		Table.MinC = C;
		Table.MinD = D;
		Table.MinE = E;
		Table.MinF = F;
		return Table;
	}
}

FCrowdLOSTable FCrowdLOSTable::Walkway() {
	// The heatmap's levels, so a report graded with the default circulation table agrees with the heatmap's colours
	return MakeTable(FruinLOS::GetMinDensity('B'), FruinLOS::GetMinDensity('C'), FruinLOS::GetMinDensity('D'),
		FruinLOS::GetMinDensity('E'), FruinLOS::GetMinDensity('F'));
}
FCrowdLOSTable FCrowdLOSTable::Queuing() { return MakeTable(0.83f, 1.08f, 1.54f, 3.57f, 5.26f); }
FCrowdLOSTable FCrowdLOSTable::Stairway() { return MakeTable(0.54f, 0.72f, 1.08f, 1.54f, 2.70f); }
FCrowdLOSTable FCrowdLOSTable::WalkwayFlow() { return MakeTable(23.f, 33.f, 49.f, 66.f, 82.f); }

FCrowdReportParams::FCrowdReportParams() {
	Tables[int32(ECrowdAreaType::Circulation)] = FCrowdLOSTable::Walkway();
	Tables[int32(ECrowdAreaType::Waiting)] = FCrowdLOSTable::Queuing();
	Tables[int32(ECrowdAreaType::Staircase)] = FCrowdLOSTable::Stairway();
	Tables[int32(ECrowdAreaType::Escalator)] = FCrowdLOSTable::Queuing();
	Tables[int32(ECrowdAreaType::Lift)] = FCrowdLOSTable::Queuing();
	GateFlowTable = FCrowdLOSTable::WalkwayFlow();
}

ECongestionLevel FCrowdReportParams::GetEffectiveCongestionLevel() const {
	return CongestionLevel == ECongestionLevel::Off ? ECongestionLevel::E : CongestionLevel;
}

TCHAR FCrowdReportParams::GetEffectiveCongestionLetter() const {
	return GetCongestionLetter(GetEffectiveCongestionLevel());
}

float FCrowdReportParams::GetCongestionThresholdValue() const {
	return GetCongestionThreshold(GetEffectiveCongestionLevel());
}

FCrowdReportParams FCrowdReportParams::FromSettings() {
	FCrowdReportParams Params;
	const UCrowdReportSettings* Report = UCrowdReportSettings::Get();
	Params.SustainedSeconds = Report->SustainedSeconds;
	Params.SurgeWindowSeconds = Report->SurgeWindowSeconds;
	Params.BucketSeconds = Report->BucketSeconds;
	Params.WaitingSpeed = Report->WaitingSpeed;
	Params.GateHeightTolerance = Report->GateHeightTolerance;
	Params.RecrossSeconds = Report->RecrossSeconds;
	Params.GateFlowTable = Report->GateFlowTable;
	for (int32 Type = 0; Type < CrowdAreaTypeCount; ++Type) {
		Params.Tables[Type] = Report->GetTable(ECrowdAreaType(Type));
	}

	const UCrowdHeatmapSettings* Heatmap = UCrowdHeatmapSettings::Get();
	Params.CongestionLevel = Heatmap->CongestionLevel;
	Params.MinCongestionSeconds = Heatmap->MinCongestionSeconds;
	Params.MergeGapSeconds = Heatmap->CongestionMergeGap;
	return Params;
}

FReplayTimelineMarker FCrowdReportProblemArea::ToTimelineMarker() const {
	FReplayTimelineMarker Marker;
	Marker.Start = Start;
	Marker.End = End;
	Marker.Label = Label;
	Marker.Color = FLinearColor::Red;
	Marker.Focus = PeakLocation;
	Marker.FocusTime = PeakTime;
	return Marker;
}
