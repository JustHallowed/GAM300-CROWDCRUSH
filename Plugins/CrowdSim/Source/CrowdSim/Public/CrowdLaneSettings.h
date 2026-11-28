#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "CrowdLaneTuning.h"
#include "CrowdLaneSettings.generated.h"

/**
 * How lane zones work (hybrid navigation): Project Settings -> Game -> Crowd Lanes, saved in DefaultGame.ini, so they ship
 * in the packaged .exe. One section per concern, each a tuning struct (CrowdLaneTuning.h) that the code hands to the part
 * of the logic it's for. Each zone's own settings (flow, lane count, belt, hold) are on the zone (ACrowdLaneZone,
 * FCrowdZoneSettings); these are the same for every zone.
 *
 * Only the edges read this: UCrowdZoneSubsystem (and its route planning), UCrowdZoneAgentProcessor, Walk To Destination.
 * Edited in the editor while playing, the zones are rebuilt with the new values (UCrowdZoneSubsystem binds to
 * OnSettingChanged; editor only, as the .exe has no settings page).
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Crowd Lanes"))
class CROWDSIM_API UCrowdLaneSettings : public UDeveloperSettings {
	GENERATED_BODY()

public:
	// Shown under Project Settings -> Game
	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	// The settings (the class default object, loaded from DefaultGame.ini; safe to read from any thread)
	static const UCrowdLaneSettings& Get() { return *GetDefault<UCrowdLaneSettings>(); }

	UPROPERTY(Config, EditAnywhere, Category = "Lanes", meta = (ShowOnlyInnerProperties))
	FCrowdLaneLayoutTuning Layout;

	UPROPERTY(Config, EditAnywhere, Category = "Routes", meta = (ShowOnlyInnerProperties))
	FCrowdRouteTuning Routes;

	UPROPERTY(Config, EditAnywhere, Category = "Lane Choice", meta = (ShowOnlyInnerProperties))
	FCrowdLaneChoiceTuning LaneChoice;

	UPROPERTY(Config, EditAnywhere, Category = "Flow", meta = (ShowOnlyInnerProperties))
	FCrowdFlowTuning Flow;

	UPROPERTY(Config, EditAnywhere, Category = "Belts", meta = (ShowOnlyInnerProperties))
	FCrowdBeltTuning Belts;

	UPROPERTY(Config, EditAnywhere, Category = "Max Inside", meta = (ShowOnlyInnerProperties))
	FCrowdGateTuning Gates;

	UPROPERTY(Config, EditAnywhere, Category = "Waiting", meta = (ShowOnlyInnerProperties))
	FCrowdWaitTuning Waiting;

	UPROPERTY(Config, EditAnywhere, Category = "Stuck", meta = (ShowOnlyInnerProperties))
	FCrowdStuckTuning Stuck;

	UPROPERTY(Config, EditAnywhere, Category = "Passing", meta = (ShowOnlyInnerProperties))
	FCrowdPassingTuning Passing;

	UPROPERTY(Config, EditAnywhere, Category = "Lift", meta = (ShowOnlyInnerProperties))
	FCrowdLiftTuning Lift;

	UPROPERTY(Config, EditAnywhere, Category = "Route Choice", meta = (ShowOnlyInnerProperties))
	FCrowdRouteChoiceTuning RouteChoice;

	UPROPERTY(Config, EditAnywhere, Category = "Dwell", meta = (ShowOnlyInnerProperties))
	FCrowdDwellTuning Dwell;

	UPROPERTY(Config, EditAnywhere, Category = "Hesitate", meta = (ShowOnlyInnerProperties))
	FCrowdHesitateTuning Hesitate;

	UPROPERTY(Config, EditAnywhere, Category = "Hurry", meta = (ShowOnlyInnerProperties))
	FCrowdHurryTuning Hurry;

	UPROPERTY(Config, EditAnywhere, Category = "Yield", meta = (ShowOnlyInnerProperties))
	FCrowdYieldTuning Yield;
};
