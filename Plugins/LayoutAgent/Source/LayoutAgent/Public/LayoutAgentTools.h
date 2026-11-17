#pragma once

#include "CoreMinimal.h"

class FMcpServer;

// The tools the layout agent offers (see Docs/LayoutAgent.md for the list)
namespace LayoutAgentTools {
	/** Adds every tool to Server: inspect and edit the layout, spawners, simulation and metrics, top-down capture, files. */
	LAYOUTAGENT_API void RegisterAll(FMcpServer& Server);

	/**
	 * Ends tool calls still waiting to answer (a run_simulation), answering them with an error. Called when the server
	 * stops, so nothing is left ticking after it (or its module) is gone.
	 */
	LAYOUTAGENT_API void CancelPendingCalls(const FString& Reason);
}
