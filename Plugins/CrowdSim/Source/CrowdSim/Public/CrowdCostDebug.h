#pragma once

#include "CoreMinimal.h"

// The debug view of smart pathing's costs (console crowd.debug.costs; nothing in Shipping). 0 = off. 1 = each zone drawn along its
// line, coloured by the wait an average agent would have getting in, with a label of what the path search sees there (open or
// closed each way, lane loads, gate wait, belt). 2 = also the agents near the camera labelled with their weights (time, wait,
// effort, crowd) and the wait they expect at the zones their routes go through (it turns on agent labels, as crowd.debug.agents 2
// does). Labels are drawn through a player's HUD: none in Simulate
namespace CrowdCostDebug {
	// The console variable's value now (always 0 in Shipping). Game thread
	CROWDSIM_API int32 Mode();

	// A wait (s) as a colour: green with none, yellow at YellowAt, red from RedAt up
	CROWDSIM_API FColor WaitColor(double WaitSeconds, double YellowAt, double RedAt);
}
