#pragma once

#include "CoreMinimal.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdSettingsSubsystem.generated.h"

/**
 * Crowd settings that can be changed while the simulation runs (Layout Editor → Agents).
 * Values are in the units shown to the user (m, m/s, s); the processors convert to Unreal units (cm) when reading.
 *
 * To add a setting: add a UPROPERTY here, clamp it in UCrowdSettingsSubsystem::SetSettings if needed, read it in
 * the processor that uses it, and add a control in UImGuiSystem::DrawAgentSettingsWindow.
 */
USTRUCT(BlueprintType)
struct CROWDSIM_API FCrowdSettings {
	GENERATED_BODY()

	// Average walking speed. Each agent keeps its own ±10% variation around it.
	// Capped by DA_CrowdAgent's Movement MaxSpeed (2 m/s).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movement", meta = (UIMin = "0.5", UIMax = "2.0", Units = "m/s"))
	float WalkingSpeed = 1.4f;

	// Shortest and longest time an agent waits at a waypoint before walking to the next one
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behaviour", meta = (UIMin = "0", UIMax = "30", Units = "s"))
	float MinWaitTime = 2.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behaviour", meta = (UIMin = "0", UIMax = "30", Units = "s"))
	float MaxWaitTime = 5.f;

	// Each agent walks to its own random spot within this distance of the waypoint, so arrivals spread out
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behaviour", meta = (UIMin = "0", UIMax = "5", Units = "m"))
	float ArrivalSpread = 2.f;

	// How far sideways from the shortest line an agent's own lane can be, so streams spread across walkways
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spacing", meta = (UIMin = "0", UIMax = "3", Units = "m"))
	float LaneSpread = 1.2f;

	// Radius of an agent's body: no two agents come closer than the sum of their radii.
	// 0.28 m is about shoulder width and allows roughly 4 people/m² when packed.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spacing", meta = (UIMin = "0.15", UIMax = "0.6", Units = "m"))
	float PersonalSpace = 0.28f;
};

/**
 * Owns the live crowd settings. Processors read them every frame, so changes apply immediately.
 */
UCLASS()
class CROWDSIM_API UCrowdSettingsSubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Crowd")
	const FCrowdSettings& GetSettings() const { return Settings; }

	UFUNCTION(BlueprintCallable, Category = "Crowd")
	void SetSettings(const FCrowdSettings& NewSettings);

	UFUNCTION(BlueprintCallable, Category = "Crowd")
	void ResetSettings() { SetSettings(FCrowdSettings()); }

	/** Settings for World, or the defaults if World has no crowd settings subsystem (e.g. an editor world). */
	static const FCrowdSettings& Get(const UWorld* World);

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	UPROPERTY()
	FCrowdSettings Settings;
};

// Mass processors on worker threads only read the settings
template<>
struct TMassExternalSubsystemTraits<UCrowdSettingsSubsystem> final {
	enum {
		GameThreadOnly = false,
		ThreadSafeWrite = false
	};
};
