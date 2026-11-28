#pragma once

#include "CoreMinimal.h"
#include "CrowdLift.h"

/**
 * What a lift looks like when it moves, with no world and no meshes: how far its doors are open and where each sliding panel is. ACrowdLift applies
 * it to the parts it builds (the cabin's doors and the landing doors at the stop the cabin is at), so the doors open and close with the cabin's own
 * phases and an agent sees the lift working.
 */
namespace CrowdLiftModel {
	/**
	 * How far open the doors are: 0 shut, 1 open. Opening ramps up over OpenSeconds, open stays 1, closing ramps down over CloseSeconds, and shut
	 * (idle, travelling) is 0. PhaseSeconds: seconds into the phase (FCabin::PhaseSeconds)
	 */
	CROWDSIM_API float DoorOpenFraction(CrowdLift::EPhase Phase, float PhaseSeconds, float OpenSeconds, float CloseSeconds);

	// A sliding panel of a door that opens from the middle: its width and where its middle is across the opening (cm, from the opening's middle)
	struct FDoorPanel {
		float Width{ 0.f };
		float CentreY{ 0.f };
	};

	/**
	 * The panel on Side (-1 or +1) of a door that fills OpeningWidth when shut (two panels meeting in the middle): shut, each is half the opening;
	 * opening, it narrows towards its own edge (it slides into the frame), never under a few centimetres, and stays pinned to that edge
	 */
	CROWDSIM_API FDoorPanel DoorPanel(float OpenFraction, float OpeningWidth, int32 Side);
}
