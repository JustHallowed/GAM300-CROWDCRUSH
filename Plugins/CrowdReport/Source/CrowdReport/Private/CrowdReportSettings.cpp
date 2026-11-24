#include "CrowdReportSettings.h"

UCrowdReportSettings::UCrowdReportSettings() {
	// The defaults live in FCrowdReportParams only (see there)
	const FCrowdReportParams Defaults;
	Circulation = Defaults.GetTable(ECrowdAreaType::Circulation);
	Waiting = Defaults.GetTable(ECrowdAreaType::Waiting);
	Staircase = Defaults.GetTable(ECrowdAreaType::Staircase);
	Escalator = Defaults.GetTable(ECrowdAreaType::Escalator);
	Lift = Defaults.GetTable(ECrowdAreaType::Lift);
	SustainedSeconds = Defaults.SustainedSeconds;
	SurgeWindowSeconds = Defaults.SurgeWindowSeconds;
	BucketSeconds = Defaults.BucketSeconds;
	WaitingSpeed = Defaults.WaitingSpeed;
	GateHeightTolerance = Defaults.GateHeightTolerance;
	RecrossSeconds = Defaults.RecrossSeconds;
	GateFlowTable = Defaults.GateFlowTable;
}

const FCrowdLOSTable& UCrowdReportSettings::GetTable(ECrowdAreaType Type) const {
	switch (Type) {
	case ECrowdAreaType::Waiting:   return Waiting;
	case ECrowdAreaType::Staircase: return Staircase;
	case ECrowdAreaType::Escalator: return Escalator;
	case ECrowdAreaType::Lift:      return Lift;
	default:                        return Circulation;
	}
}
