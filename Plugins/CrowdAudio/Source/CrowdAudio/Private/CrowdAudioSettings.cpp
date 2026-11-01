#include "CrowdAudioSettings.h"
#include "Sound/SoundBase.h"

UCrowdAudioSettings::UCrowdAudioSettings() {
	CategoryName = TEXT("Game");
}

bool UCrowdAudioSettings::HasDiscreteSound() const {
	// Only whether something is set, not whether it loads (that is checked once loaded, in the subsystem).
	// DiscreteSound counts in both modes: footsteps fall back to it.
	if (!DiscreteSound.IsNull()) return true;
	return DiscreteVoiceMode == ECrowdAudioVoiceMode::Footsteps
		&& FootstepSounds.ContainsByPredicate([](const TSoftObjectPtr<USoundBase>& Sound) { return !Sound.IsNull(); });
}
