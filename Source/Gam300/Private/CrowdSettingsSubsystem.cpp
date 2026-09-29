#include "CrowdSettingsSubsystem.h"
#include "Engine/World.h"

void UCrowdSettingsSubsystem::SetSettings(const FCrowdSettings& NewSettings) {
	Settings = NewSettings;

	// Keep the values usable whatever a caller passes in
	Settings.WalkingSpeed = FMath::Max(Settings.WalkingSpeed, 0.1f);
	Settings.MinWaitTime = FMath::Max(Settings.MinWaitTime, 0.f);
	Settings.MaxWaitTime = FMath::Max(Settings.MaxWaitTime, Settings.MinWaitTime);
	Settings.ArrivalSpread = FMath::Max(Settings.ArrivalSpread, 0.f);
	Settings.LaneSpread = FMath::Max(Settings.LaneSpread, 0.f);
	Settings.PersonalSpace = FMath::Max(Settings.PersonalSpace, 0.05f);
}

const FCrowdSettings& UCrowdSettingsSubsystem::Get(const UWorld* World) {
	static const FCrowdSettings Defaults;
	const UCrowdSettingsSubsystem* Subsystem{ World ? World->GetSubsystem<UCrowdSettingsSubsystem>() : nullptr };
	return Subsystem ? Subsystem->Settings : Defaults;
}

bool UCrowdSettingsSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}
