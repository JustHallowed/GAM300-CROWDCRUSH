#include "CrowdReportSettings.h"

UCrowdReportSettings::UCrowdReportSettings() {
	// The defaults live in FCrowdReportParams only (see there)
	const FCrowdReportParams Defaults;
	SustainedSeconds = Defaults.SustainedSeconds;
	SurgeWindowSeconds = Defaults.SurgeWindowSeconds;
	BucketSeconds = Defaults.BucketSeconds;
	WaitingSpeed = Defaults.WaitingSpeed;
	GateHeightTolerance = Defaults.GateHeightTolerance;
	RecrossSeconds = Defaults.RecrossSeconds;
	GateFlowTable = Defaults.GateFlowTable;
}
