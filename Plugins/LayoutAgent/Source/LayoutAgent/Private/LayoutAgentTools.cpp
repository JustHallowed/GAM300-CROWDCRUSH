#include "LayoutAgentTools.h"

#include "Tools/AgentTools.h"

void LayoutAgentTools::RegisterAll(FMcpServer& Server) {
	AgentTools::RegisterLayoutTools(Server);
	AgentTools::RegisterCrowdTools(Server);
	AgentTools::RegisterSimulationTools(Server);
	AgentTools::RegisterCaptureTool(Server);
	AgentTools::RegisterFileTools(Server);
}

void LayoutAgentTools::CancelPendingCalls(const FString& Reason) {
	AgentTools::CancelActiveRun(Reason);
}
