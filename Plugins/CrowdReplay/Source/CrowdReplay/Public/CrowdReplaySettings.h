#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "CrowdReplaySettings.generated.h"

class UMaterialInterface;
class UStaticMesh;

/**
 * Settings for recording and replaying the crowd (Project Settings -> Game -> Crowd Replay). Baked into the packaged .exe.
 * See UCrowdReplaySubsystem.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Crowd Replay"))
class CROWDREPLAY_API UCrowdReplaySettings : public UDeveloperSettings {
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	static const UCrowdReplaySettings* Get() { return GetDefault<UCrowdReplaySettings>(); }

	// Agent positions recorded per second. Scrubbing interpolates between them. About 8 bytes per agent per sample
	UPROPERTY(Config, EditAnywhere, Category = "Recording", meta = (ClampMin = "1", ClampMax = "30", Units = "Hz"))
	float AgentSampleRate = 10.f;

	// Seconds between checks of the layout objects (placed, moved, deleted) and the gate counts
	UPROPERTY(Config, EditAnywhere, Category = "Recording", meta = (ClampMin = "0.05", ClampMax = "2", Units = "s"))
	float LayoutSampleInterval = 0.25f;

	// Longest stretch kept: older parts are dropped. 300 agents for 30 minutes take about 45 MB
	UPROPERTY(Config, EditAnywhere, Category = "Recording", meta = (ClampMin = "1", Units = "min"))
	float MaxRecordedMinutes = 30.f;

	// Mesh drawn for each agent while scrubbing, if the agents' entity config has no static mesh to use
	UPROPERTY(Config, EditAnywhere, Category = "Playback")
	TSoftObjectPtr<UStaticMesh> PreviewMeshFallback;

	// Material on the scrub preview's agents, e.g. a tint to tell them from the live crowd. None: the agents' own
	UPROPERTY(Config, EditAnywhere, Category = "Playback")
	TSoftObjectPtr<UMaterialInterface> PreviewMaterial;

	// Run from Here follows the recording up to its end: each agent's distance from its recorded position halves in this time
	UPROPERTY(Config, EditAnywhere, Category = "Run from Here", meta = (ClampMin = "0.02", ClampMax = "5", Units = "s"))
	float GuidedCorrectionTime = 0.3f;

	// An agent further than this from its recorded position is made again there (path planned again) instead of pulled
	UPROPERTY(Config, EditAnywhere, Category = "Run from Here", meta = (ClampMin = "10", Units = "cm"))
	float GuidedRebuildDistance = 200.f;

	// An agent whose step or target waypoint differs from the recording this long is made again with the recorded ones
	UPROPERTY(Config, EditAnywhere, Category = "Run from Here", meta = (ClampMin = "0", ClampMax = "10", Units = "s"))
	float GuidedStateGrace = 1.f;

	// Compress replay files (zlib). They're about a quarter of the size
	UPROPERTY(Config, EditAnywhere, Category = "Files")
	bool bCompressFiles = true;
};
