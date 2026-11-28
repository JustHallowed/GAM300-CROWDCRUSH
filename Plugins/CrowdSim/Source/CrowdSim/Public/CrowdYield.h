#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneTuning.h"

/**
 * Giving way to someone who needs room, with no world and no Mass (UCrowdYieldProcessor applies it). An agent that needs room (a wheelchair user, someone in a
 * great hurry) asks the agents ahead of it in its way to step aside; each steps, gently, to the side of the asker's line it is already on, as readily as its own
 * Patience goes (a defiant one less). The "in the way" geometry is passing's (CrowdPassing::Ask): near and right in line asks most. All vectors are in the floor
 * plane (Z ignored); Unreal's X is forward and Y is right.
 */
namespace CrowdYield {
	// How much room an agent needs, 0..1: a disabled agent's NeedDisabled, else a hurried one's NeedHurried, else nothing
	CROWDSIM_API float NeedOf(const FCrowdYieldTuning& Tuning, bool bDisabled, bool bHurried);

	// How readily an agent gives way, 0..1: by its Patience, less by its Defiance
	CROWDSIM_API float Consideration(const FCrowdYieldTuning& Tuning, float Patience, float Defiance);

	// What the agent heading along Forward (unit) asks of one at Offset from it: how much (0..1, passing's Ask: nothing behind it, beyond Reach, or out to the
	// side by HalfWidth), and on which side of its line that one is (+1 to its left, -1 to its right, 0 when exactly in line)
	struct FAsk {
		float Amount{ 0.f };
		float SideOfLine{ 0.f };
	};
	CROWDSIM_API FAsk AskOf(const FVector& Forward, const FVector& Offset, float Reach, float HalfWidth);

	// The sideways acceleration (cm/s^2) the asked agent is given: away from the asker's line (to the side it is on; exactly in line, to its own left when
	// bPreferLeft: Forward is the asker's heading and the way the asked agent steps is across it), by Ask x Need x Consideration of the full acceleration
	CROWDSIM_API FVector SideAcceleration(const FCrowdYieldTuning& Tuning, const FVector& Forward, const FAsk& Ask, float Need, float Consideration, bool bPreferLeft);
}
