#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "LayoutAgentSettings.generated.h"

/**
 * Settings for the layout agent's MCP server (Project Settings -> Game -> Layout Agent). Baked into the packaged .exe.
 * The server can also be started with -LayoutAgent (and -LayoutAgentPort=<n>) or the console command LayoutAgent.Start.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Layout Agent"))
class LAYOUTAGENT_API ULayoutAgentSettings : public UDeveloperSettings {
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	static const ULayoutAgentSettings* Get() { return GetDefault<ULayoutAgentSettings>(); }

	// Start the server with every game (PIE and the .exe). Off: only with -LayoutAgent or LayoutAgent.Start
	UPROPERTY(Config, EditAnywhere, Category = "Server")
	bool bAutoStart = false;

	// Port of http://localhost:<Port>/mcp. Not 8000: the editor's own MCP server (ModelContextProtocol plugin) uses that
	UPROPERTY(Config, EditAnywhere, Category = "Server", meta = (ClampMin = "1024", ClampMax = "65535"))
	int32 Port = 8100;

	// Longest run_simulation an agent may ask for, in simulated seconds
	UPROPERTY(Config, EditAnywhere, Category = "Tools", meta = (ClampMin = "1", Units = "s"))
	float MaxRunSeconds = 300.f;
};
