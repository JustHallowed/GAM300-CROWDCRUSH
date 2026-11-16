#pragma once

#include "CoreMinimal.h"
#include "HttpRouteHandle.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "LayoutAgentServer.generated.h"

class FMcpServer;
class IHttpRouter;

/**
 * The layout agent's MCP endpoint: http://localhost:<port>/mcp (Streamable HTTP, plain JSON responses), serving the
 * tools in LayoutAgentTools.h on whatever level the game has open. Lives as long as the game instance, so an agent stays
 * connected across opening projects and going back to the menu.
 * Off unless asked for: ULayoutAgentSettings::bAutoStart, the command line -LayoutAgent[ -LayoutAgentPort=<n>], or the
 * console commands LayoutAgent.Start [port] / LayoutAgent.Stop. Listens on localhost only and refuses requests from web
 * pages (an Origin header that isn't localhost).
 */
UCLASS()
class LAYOUTAGENT_API ULayoutAgentServer : public UGameInstanceSubsystem {
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Starts listening on Port (0: the settings' port). False if it couldn't (port taken). Already running: restarts. */
	bool Start(int32 Port = 0);
	void Stop();

	bool IsRunning() const { return RouteHandle.IsValid(); }
	int32 GetPort() const { return RunningPort; }

private:
	TSharedPtr<FMcpServer> Mcp;
	TSharedPtr<IHttpRouter> Router;
	FHttpRouteHandle RouteHandle;
	FHttpRouteHandle OtherVerbsHandle;
	int32 RunningPort = 0;
};
