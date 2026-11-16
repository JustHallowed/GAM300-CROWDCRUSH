#pragma once

#include "CoreMinimal.h"

class UCrowdSimulationSubsystem;

// Simulation commands shared by the Simulation bar (UImGuiSystem) and the layout agent (LayoutAgent plugin), so both do the same
namespace LayoutSimulation {
	/**
	 * Restart Simulation: a new crowd on the layout as it is now, and analytics from zero (CrowdSim can't reach
	 * CrowdAnalytics, so they're reset here). Goes back to the end of the replay timeline first. Release the selection
	 * before calling while the timeline shows the past: going back to the end may delete or make again placed objects.
	 */
	LAYOUTEDITOR_API void Restart(UCrowdSimulationSubsystem& Simulation);
}
