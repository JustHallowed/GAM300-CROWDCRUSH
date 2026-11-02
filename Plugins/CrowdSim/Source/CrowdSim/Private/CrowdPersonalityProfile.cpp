#include "CrowdPersonalityProfile.h"

FCrowdPersonality UCrowdPersonalityProfile::Roll() const {
	FCrowdPersonality P;
	/*
	P.Pace = RollIn(Pace);
	P.Curiosity = RollIn(Curiosity);
	P.Sociability = RollIn(Sociability);
	P.Patience = RollIn(Patience);
	P.Nervousness = RollIn(Nervousness); */

	P.Pace = Pace.GetRandomValue();
	P.Curiosity = Curiosity.GetRandomValue();
	P.Sociability = Sociability.GetRandomValue();
	P.Patience = Patience.GetRandomValue();
	P.Nervousness = Nervousness.GetRandomValue();

	return P;
}