#include "CrowdAudioSubsystem.h"
#include "CrowdAudioSettings.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/ReverbEffect.h"
#include "GameFramework/Pawn.h"
#include "NavigationSystem.h"

namespace {
	// Scores (and voice candidates) older than this (s of world time) mean the crowd processor isn't running, e.g. no agents
	constexpr double StaleScoreTime{ 1.0 };

	// Crossfade (s) each time the reverb is (re)activated (when and how often: CrowdAudio::ShouldApplyReverb)
	constexpr float ReverbFadeTime{ 0.3f };
	// How far below the camera (cm) the floor is looked for (see CrowdAudio::ProbeOrigin)
	constexpr float FloorSearchDistance{ 10000.f };
	// A probe origin that moved further than this (cm) since the last frame (the camera rose above MaxListenerHeight,
	// or flew over a step in the floor) gets the whole fan retraced, so the rays aren't from different places
	constexpr float ProbeOriginJump{ 100.f };

	CrowdAudio::FSpaceMapping MakeSpaceMapping(const CrowdAudio::FSpaceTuning& Tuning) {
		return CrowdAudio::MakeSpaceMapping(Tuning.SmallSize, Tuning.LargeSize, Tuning.ProbeRadius,
			Tuning.MinDecay, Tuning.MaxDecay, Tuning.MaxWet);
	}

	// Full send into the world reverb whatever the distance: how much reverb is heard is set by the reverb's own
	// volume, which follows the space (UCrowdAudioSubsystem::UpdateSpace)
	void EnableFullReverbSend(FSoundAttenuationSettings& Attenuation) {
		Attenuation.bEnableReverbSend = true;
		Attenuation.ReverbSendMethod = EReverbSendMethod::Manual;
		Attenuation.ManualReverbSendLevel = 1.f;
	}
}

bool UCrowdAudioSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UCrowdAudioSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdAudioSubsystem, STATGROUP_Tickables);
}

void UCrowdAudioSubsystem::Deinitialize() {
	DeactivateReverb();
	StopSound();
	if (AudioComponent) {
		AudioComponent->DestroyComponent();
		AudioComponent = nullptr;
	}
	StopVoices();
	ResizeVoicePool(0);
	Super::Deinitialize();
}

bool UCrowdAudioSubsystem::GetListenerLocation(FVector& OutLocation) const {
	const APlayerController* Controller{ GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr };
	if (!Controller) return false;
	if (Controller->PlayerCameraManager) {
		OutLocation = Controller->PlayerCameraManager->GetCameraLocation();
		return true;
	}
	if (const APawn* Pawn{ Controller->GetPawn() }) {
		OutLocation = Pawn->GetActorLocation();
		return true;
	}
	return false;
}

void UCrowdAudioSubsystem::SubmitCrowdScore(float InScore, float InNearScore) {
	Score = InScore;
	NearScore = InNearScore;
	LastScoreTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.;
}

bool UCrowdAudioSubsystem::WantsDiscreteCandidates() const {
	const UCrowdAudioSettings* Settings{ UCrowdAudioSettings::Get() };
	if (!(Settings->bEnabled && Settings->bDiscreteVoices && Settings->MaxDiscreteVoices > 0 && Settings->HasDiscreteSound())) return false;
	// Set but failed to load (renamed, not cooked): voices off, rather than agents holding silent voices that duck the ambience.
	// Before the first UpdateVoices nothing is loaded yet, so assume it will load.
	return !bVoiceAssetsLoaded || GetLoadedVoiceSound(*Settings) != nullptr;
}

USoundBase* UCrowdAudioSubsystem::GetLoadedVoiceSound(const UCrowdAudioSettings& Settings) const {
	// Footsteps: any of them will do to create the component, PlayFootstep swaps the sound per step
	if (Settings.DiscreteVoiceMode == ECrowdAudioVoiceMode::Footsteps && !FootstepSounds.IsEmpty()) return FootstepSounds[0];
	return VoiceSound;
}

bool UCrowdAudioSubsystem::IsVoiced(FMassEntityHandle Entity) const {
	return VoiceSlots.ContainsByPredicate([Entity](const CrowdAudio::FVoiceSlot& Slot) { return Slot.Entity.IsSet() && Slot.Entity == Entity; });
}

int32 UCrowdAudioSubsystem::GetNumActiveVoices() const {
	int32 Count{};
	for (const CrowdAudio::FVoiceSlot& Slot : VoiceSlots) {
		if (Slot.Entity.IsSet() && Slot.Gain > 0.f) ++Count;
	}
	return Count;
}

void UCrowdAudioSubsystem::SubmitDiscreteCandidates(TConstArrayView<CrowdAudio::FCandidate> Candidates) {
	ResizeVoicePool(UCrowdAudioSettings::Get()->MaxDiscreteVoices);

	// Voices move from the previous sampled position to this one over the time between two samples. A gap longer
	// than StaleScoreTime (first sample, Mass restarted) isn't a real spacing and is ignored; the 0.01 s floor
	// keeps the interpolation from dividing by ~0.
	const double Now{ GetWorld() ? GetWorld()->GetTimeSeconds() : 0. };
	if (Now > LastCandidateTime && Now - LastCandidateTime < StaleScoreTime) CandidateSpacing = FMath::Max(Now - LastCandidateTime, 0.01);
	LastCandidateTime = Now;

	CrowdAudio::AssignVoices(VoiceSlots, Candidates);
}

void UCrowdAudioSubsystem::ResizeVoicePool(int32 NumVoices) {
	NumVoices = FMath::Max(NumVoices, 0);
	if (VoiceSlots.Num() == NumVoices && VoiceComponents.Num() == NumVoices) return;
	for (int32 i{ NumVoices }; i < VoiceComponents.Num(); ++i) {
		if (VoiceComponents[i]) VoiceComponents[i]->DestroyComponent();
	}
	VoiceSlots.SetNum(NumVoices);
	VoiceComponents.SetNum(NumVoices);
}

void UCrowdAudioSubsystem::StopVoices() {
	for (UAudioComponent* Component : VoiceComponents) {
		if (Component && Component->IsPlaying()) Component->Stop();
	}
	for (CrowdAudio::FVoiceSlot& Slot : VoiceSlots) Slot = CrowdAudio::FVoiceSlot{};
}

void UCrowdAudioSubsystem::LoadVoiceAssets(const UCrowdAudioSettings& Settings) {
	// Once per world: the settings page is edited between sessions, not while playing
	if (bVoiceAssetsLoaded) return;
	bVoiceAssetsLoaded = true;

	VoiceSound = Settings.DiscreteSound.LoadSynchronous();
	for (const TSoftObjectPtr<USoundBase>& Footstep : Settings.FootstepSounds) {
		if (USoundBase* Sound{ Footstep.LoadSynchronous() }) FootstepSounds.Add(Sound);
	}
	VoiceAttenuation = Settings.DiscreteAttenuation.LoadSynchronous();
	VoiceConcurrency = Settings.DiscreteConcurrency.LoadSynchronous();
}

UAudioComponent* UCrowdAudioSubsystem::GetOrCreateVoiceComponent(int32 Index, USoundBase* Sound, const UCrowdAudioSettings& Settings) {
	if (UAudioComponent* Existing{ VoiceComponents[Index] }) return Existing;
	if (!Sound) return nullptr;

	FAudioDevice::FCreateComponentParams Params{ GetWorld() };
	Params.AttenuationSettings = VoiceAttenuation;
	if (VoiceConcurrency) Params.ConcurrencySet.Add(VoiceConcurrency.Get());
	// No location here: CreateComponent doesn't create short sounds (footsteps) that start out of earshot. The component
	// is reused for the whole session and moved every frame, so where it is at creation doesn't matter.
	UAudioComponent* Component{ FAudioDevice::CreateComponent(Sound, Params) };
	// Null without an audio device (-nosound, dedicated server, automation with audio off)
	if (!Component) return nullptr;

	Component->bAllowSpatialization = true;
	if (!VoiceAttenuation) {
		// Full volume within 1 m, silent at the release radius (where the voice is let go anyway), and not
		// spatialised right next to the camera so a voice passing through the listener doesn't jump between the ears
		FSoundAttenuationSettings& Attenuation{ Component->AttenuationOverrides };
		Attenuation.bAttenuate = true;
		Attenuation.bSpatialize = true;
		Attenuation.AttenuationShape = EAttenuationShape::Sphere;
		// Sphere: X is the full-volume radius (cm). Falloff starts there, hence the - 100 to end at the release
		// radius; at least 1 m so a tiny release radius can't give a zero or negative falloff.
		Attenuation.AttenuationShapeExtents = FVector(100., 0., 0.);
		Attenuation.FalloffDistance = FMath::Max(Settings.DiscreteRadius * Settings.DiscreteReleaseScale * 100.f - 100.f, 100.f);
		Attenuation.NonSpatializedRadiusStart = 150.f;
		Attenuation.NonSpatializedRadiusEnd = 50.f;
		EnableFullReverbSend(Attenuation);
		Component->bOverrideAttenuation = true;
	}
	VoiceComponents[Index] = Component;
	return Component;
}

void UCrowdAudioSubsystem::PlayFootstep(CrowdAudio::FVoiceSlot& Slot, UAudioComponent& Component, const UCrowdAudioSettings& Settings) {
	static const FName SpeedParam{ TEXT("Speed") };
	static const FName StepTrigger{ TEXT("Step") };

	// Never the same step sound twice in a row; without footstep sounds the component keeps DiscreteSound
	const int32 SoundIndex{ CrowdAudio::PickOtherIndex(Slot.LastSoundIndex, FootstepSounds.Num(), FMath::FRand()) };
	if (SoundIndex != INDEX_NONE) {
		Slot.LastSoundIndex = SoundIndex;
		if (Component.Sound != FootstepSounds[SoundIndex]) Component.SetSound(FootstepSounds[SoundIndex]);
	}

	Component.SetVolumeMultiplier(Settings.DiscreteVolume * Slot.Gain);
	// cm/s to m/s, the unit the MetaSound gets
	Component.SetFloatParameter(SpeedParam, Slot.Speed / 100.f);
	// Restarts the sound; the trigger is sent after, because triggers only reach a sound that is playing.
	// A footstep MetaSound must play from only one of On Play or Step, otherwise every step is heard twice.
	Component.Play();
	Component.SetTriggerParameter(StepTrigger);
}

float UCrowdAudioSubsystem::UpdateVoices(const UCrowdAudioSettings& Settings, float DeltaTime) {
	if (!WantsDiscreteCandidates()) {
		StopVoices();
		return 0.f;
	}
	LoadVoiceAssets(Settings);
	USoundBase* Sound{ GetLoadedVoiceSound(Settings) };
	if (!Sound) {
		// From now on WantsDiscreteCandidates is false, so the processor stops sending candidates
		if (!bWarnedVoiceSoundMissing) {
			bWarnedVoiceSoundMissing = true;
			UE_LOG(LogTemp, Warning, TEXT("CrowdAudioSubsystem: the discrete voice sound (DiscreteSound / FootstepSounds) didn't load, discrete voices are off"));
		}
		StopVoices();
		return 0.f;
	}
	ResizeVoicePool(Settings.MaxDiscreteVoices);

	// The processor stopped sending candidates (no agents, Mass not running): every voice fades out
	const double Now{ GetWorld()->GetTimeSeconds() };
	if (Now - LastCandidateTime >= StaleScoreTime) {
		for (CrowdAudio::FVoiceSlot& Slot : VoiceSlots) Slot.bWanted = false;
	}
	// Interpolate between the last two samples rather than extrapolate past the latest: voices trail their agents by
	// one sample (0.1 s, too little to hear) but never overshoot when an agent stops or turns. Clamped, so a late
	// sample holds the voice at the latest position.
	const float Alpha{ float(FMath::Clamp((Now - LastCandidateTime) / CandidateSpacing, 0., 1.)) };
	const bool bFootsteps{ Settings.DiscreteVoiceMode == ECrowdAudioVoiceMode::Footsteps };
	// m/s to cm/s, like Slot.Speed
	const float MinStepSpeed{ Settings.FootstepMinSpeed * 100.f };
	static const FName SpeedParam{ TEXT("Speed") };

	float GainSum{};
	for (int32 i{}; i < VoiceSlots.Num(); ++i) {
		CrowdAudio::FVoiceSlot& Slot{ VoiceSlots[i] };
		if (!Slot.Entity.IsSet()) continue;

		// Manual fade instead of UAudioComponent::FadeIn/FadeOut: a voice whose agent comes back has to reverse from
		// its current gain, and the gain is also read for the ambience duck and the steal threshold
		Slot.Gain = CrowdAudio::StepGain(Slot.Gain, Slot.bWanted, Settings.DiscreteFadeInTime, Settings.DiscreteFadeOutTime, DeltaTime);
		if (!Slot.bWanted && Slot.Gain <= 0.f) {
			// Faded out (agent walked away, was destroyed, or lost its voice to a closer one): free the slot
			if (UAudioComponent* Component{ VoiceComponents[i] }; Component && Component->IsPlaying()) Component->Stop();
			Slot = CrowdAudio::FVoiceSlot{};
			continue;
		}

		// No component (no audio device): nothing is heard, so it doesn't count towards the ambience duck either
		UAudioComponent* Component{ GetOrCreateVoiceComponent(i, Sound, Settings) };
		if (!Component) continue;
		Component->SetWorldLocation(FMath::Lerp(Slot.From, Slot.To, Alpha));

		const bool bStart{ Slot.bNeedsStart };
		if (bStart) {
			Slot.bNeedsStart = false;
			// Random first step, so agents that get a voice together don't walk in step
			Slot.StepPhase = FMath::FRand();
		}
		Component->SetVolumeMultiplier(Settings.DiscreteVolume * Slot.Gain);

		bool bAudible{};
		if (bFootsteps) {
			const int32 Steps{ CrowdAudio::AdvanceStepPhase(Slot.StepPhase, Slot.Speed,
				MinStepSpeed, Settings.FootstepStrideLength * 100.f, DeltaTime) };
			// Several steps in one long frame would only restart the same sound, so one is played
			if (Steps > 0) PlayFootstep(Slot, *Component, Settings);
			// A standing agent makes no steps, so it doesn't duck the ambience
			bAudible = Slot.Speed >= MinStepSpeed && Slot.Speed > 0.f;
		} else {
			// cm/s to m/s
			Component->SetFloatParameter(SpeedParam, Slot.Speed / 100.f);
			// Also restart a wanted voice that stopped by itself (concurrency limit, a sound that isn't looping)
			if (bStart || (Slot.bWanted && !Component->IsPlaying())) {
				if (Component->Sound != Sound) Component->SetSound(Sound);
				// Start somewhere in the loop so voices playing the same sound don't line up. Duration is the real
				// length even for looping waves (GetDuration reports them as endless); 0 or endless for MetaSounds.
				const float Length{ Sound->Duration };
				const bool bRandomStart{ Settings.bDiscreteRandomStartTime && Length > 0.f && Length < INDEFINITELY_LOOPING_DURATION };
				Component->Play(bRandomStart ? FMath::FRandRange(0.f, Length) : 0.f);
			}
			bAudible = Component->IsPlaying();
		}
		if (bAudible) GainSum += Slot.Gain;
	}
	return GainSum;
}

CrowdAudio::FSpaceTuning UCrowdAudioSubsystem::GetProjectSpaceTuning() {
	const UCrowdAudioSettings& Settings{ *UCrowdAudioSettings::Get() };
	CrowdAudio::FSpaceTuning Tuning;
	Tuning.bEnabled = Settings.bSpaceReverb;
	Tuning.ProbeRadius = Settings.SpaceProbeRadius;
	Tuning.HorizontalRays = Settings.SpaceHorizontalRays;
	Tuning.RaysPerTick = Settings.SpaceRaysPerTick;
	Tuning.SmallSize = Settings.SpaceSmallSize;
	Tuning.LargeSize = Settings.SpaceLargeSize;
	Tuning.MinDecay = Settings.SpaceMinDecay;
	Tuning.MaxDecay = Settings.SpaceMaxDecay;
	Tuning.MaxWet = Settings.SpaceMaxWet;
	Tuning.AttackTime = Settings.SpaceAttackTime;
	Tuning.ReleaseTime = Settings.SpaceReleaseTime;
	Tuning.Gain = CrowdAudio::DefaultReverbGain;
	return CrowdAudio::ClampSpaceTuning(Tuning);
}

CrowdAudio::FSpaceTuning UCrowdAudioSubsystem::GetSpaceTuning() const {
	return SpaceOverride.bOverrideTuning ? SpaceOverride.Tuning : GetProjectSpaceTuning();
}

void UCrowdAudioSubsystem::SetSpaceOverride(const CrowdAudio::FSpaceOverride& Override) {
	SpaceOverride = Override;
	SpaceOverride.Tuning = CrowdAudio::ClampSpaceTuning(Override.Tuning);
	SpaceOverride.ForcedDecay = FMath::Clamp(Override.ForcedDecay, 0.1f, 20.f);
	SpaceOverride.ForcedWet = FMath::Clamp(Override.ForcedWet, 0.f, 1.f);
}

FName UCrowdAudioSubsystem::GetReverbTag() const {
	return FName(TEXT("CrowdAudioSpace"), GetWorld() ? int32(GetWorld()->GetUniqueID()) : 0);
}

void UCrowdAudioSubsystem::DeactivateReverb() {
	if (!bReverbActive) return;
	bReverbActive = false;
	if (GetWorld()) UGameplayStatics::DeactivateReverbEffect(GetWorld(), GetReverbTag());
}

void UCrowdAudioSubsystem::ResetSpace() {
	DeactivateReverb();
	// Outside DeactivateReverb's early return: also reset when nothing was active yet (no listener, switched off and on
	// before the first application)
	ProbeDistances.Reset();
	NextProbeRay = 0;
	bProbeFilled = false;
	bProbeFromFloor = false;
	MeasuredSpace = SmoothedSpace = CrowdAudio::FSpaceProbe{};
	bSpaceInitialised = false;
}

void UCrowdAudioSubsystem::ApplyReverb(const CrowdAudio::FReverbTarget& Target, float Gain) {
	// A gain change (debug override) goes out at once, like a big decay or wet change
	const bool bGainChanged{ bReverbActive && FMath::Abs(Gain - AppliedGain) > CrowdAudio::ReverbMinWetChange
		&& SecondsSinceReverbApplied >= CrowdAudio::ReverbUpdateInterval };
	if (!bGainChanged && !CrowdAudio::ShouldApplyReverb(bReverbActive, SecondsSinceReverbApplied, AppliedReverb, Target)) return;

	// The inactive one of the two effects: the engine reads (copies) a reverb's settings only when it is handed a
	// different object, so new settings go into the other one. Made in code, so nothing has to be cooked for the .exe.
	ActiveReverbEffect = 1 - ActiveReverbEffect;
	TObjectPtr<UReverbEffect>& Effect{ ReverbEffects[ActiveReverbEffect] };
	if (!Effect) {
		// Outer is the transient package, not this subsystem: the audio device keeps a reference to the last reverb until
		// its next update, which would keep the old world alive past a map change (reported as a leaked world)
		Effect = NewObject<UReverbEffect>(GetTransientPackage(), NAME_None, RF_Transient);
	}
	// Only the level and the tail change; sweeping the delay lines during every crossfade could be heard
	Effect->Gain = Gain;
	Effect->DecayTime = Target.DecayTime;
	// Priority 1: wins over an AudioVolume reverb of a lower priority (default 0); a volume of priority 1 or more overrides it
	UGameplayStatics::ActivateReverbEffect(GetWorld(), Effect, GetReverbTag(), 1.f, Target.Wet, ReverbFadeTime);
	UE_LOG(LogTemp, Verbose, TEXT("CrowdAudioSubsystem: space enclosure %.2f size %.1f m -> reverb decay %.2f s wet %.2f"),
		SmoothedSpace.Enclosure, GetSpaceSize(), Target.DecayTime, Target.Wet);

	bReverbActive = true;
	AppliedReverb = Target;
	AppliedGain = Gain;
	SecondsSinceReverbApplied = 0.f;
}

float UCrowdAudioSubsystem::FindFloorDistance(const FVector& Listener, const FCollisionQueryParams& Query) const {
	// The walkable floor from the navmesh first: a trace from a camera above the station often lands on top of a wall
	// or barrier, and the rays from 1.7 m above that would pass over every other wall (open air). The nearest navmesh
	// in a tall box can also be above the camera (a floor overhead); that, or no navmesh, falls back to the trace.
	if (const UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) }) {
		FNavLocation Floor;
		if (NavSys->ProjectPointToNavigation(Listener, Floor, FVector(50.f, 50.f, FloorSearchDistance)) && Floor.Location.Z <= Listener.Z) {
			return float(Listener.Z - Floor.Location.Z);
		}
	}
	FHitResult Hit;
	if (!GetWorld()->LineTraceSingleByChannel(Hit, Listener, Listener - FVector(0., 0., FloorSearchDistance), ECC_Visibility, Query)
		|| Hit.bStartPenetrating) {
		return -1.f;
	}
	return Hit.Distance;
}

FCollisionQueryParams UCrowdAudioSubsystem::MakeProbeQuery() const {
	// The player's pawn is at the listener and would block the rays, and so would the gizmo it owns. Mass agents have no
	// collision, and the throughput planes and their proxies ignore Visibility, so the crowd itself is never hit.
	FCollisionQueryParams Query{ SCENE_QUERY_STAT(CrowdAudioSpace), false };
	if (const APlayerController* Controller{ GetWorld()->GetFirstPlayerController() }) {
		if (const APawn* Pawn{ Controller->GetPawn() }) {
			Query.AddIgnoredActor(Pawn);
			Query.AddIgnoredActors(Pawn->Children);
		}
	}
	return Query;
}

float UCrowdAudioSubsystem::TraceProbeRay(const FVector& Start, const FVector& End, const FCollisionQueryParams& Query) const {
	FHitResult Hit;
	if (!GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Query)) return CrowdAudio::ProbeNoHit;
	return Hit.bStartPenetrating ? CrowdAudio::ProbeStartedInside : Hit.Distance;
}

void UCrowdAudioSubsystem::TraceProbe(const CrowdAudio::FSpaceTuning& Tuning, const FVector& Listener) {
	// Tuning is clamped (GetSpaceTuning), so there is at least one horizontal ray
	const int32 NumHorizontal{ Tuning.HorizontalRays };
	const int32 NumRays{ NumHorizontal + 1 };
	const float MaxDistance{ Tuning.ProbeRadius * 100.f };
	if (ProbeDistances.Num() != NumRays) {
		// Only the ray buffer starts over; the smoothed space carries on, so changing the ray count doesn't jump
		ProbeDistances.Init(CrowdAudio::ProbeNoHit, NumRays);
		NextProbeRay = 0;
		bProbeFilled = false;
	}

	const FCollisionQueryParams Query{ MakeProbeQuery() };
	const FVector Origin{ CrowdAudio::ProbeOrigin(Listener, FindFloorDistance(Listener, Query)) };
	if (FVector::DistSquared(Origin, ProbeOriginLocation) > FMath::Square(ProbeOriginJump)) bProbeFilled = false;
	ProbeOriginLocation = Origin;
	bProbeFromFloor = !Origin.Equals(Listener);

	// The whole fan the first time (and after a jump), then a few rays per frame
	const int32 NumTraces{ bProbeFilled ? FMath::Min(Tuning.RaysPerTick, NumRays) : NumRays };
	for (int32 i{}; i < NumTraces; ++i) {
		const int32 Ray{ NextProbeRay };
		NextProbeRay = (NextProbeRay + 1) % NumRays;
		ProbeDistances[Ray] = TraceProbeRay(Origin, Origin + CrowdAudio::ProbeDirection(Ray, NumHorizontal) * MaxDistance, Query);
	}
	bProbeFilled = true;

	MeasuredSpace = CrowdAudio::SummariseProbe(
		TConstArrayView<float>(ProbeDistances).Left(NumHorizontal), ProbeDistances[NumHorizontal], MaxDistance);
}

void UCrowdAudioSubsystem::SmoothSpace(const CrowdAudio::FSpaceTuning& Tuning, float DeltaTime) {
	if (!bSpaceInitialised) {
		bSpaceInitialised = true;
		SmoothedSpace = MeasuredSpace;
		return;
	}
	// Attack is for going into a more enclosed space, release for coming out. Enclosure rises going in, but the size
	// falls (smaller room than outside), so the size gets the two the other way round; otherwise leaving a room the
	// size would grow fast while the enclosure falls slowly, briefly sounding like a big hall.
	SmoothedSpace.Enclosure = CrowdAudio::StepToward(SmoothedSpace.Enclosure, MeasuredSpace.Enclosure, DeltaTime, Tuning.AttackTime, Tuning.ReleaseTime);
	SmoothedSpace.Size = CrowdAudio::StepToward(SmoothedSpace.Size, MeasuredSpace.Size, DeltaTime, Tuning.ReleaseTime, Tuning.AttackTime);
}

void UCrowdAudioSubsystem::UpdateSpace(const CrowdAudio::FSpaceTuning& Tuning, float DeltaTime) {
	if (!Tuning.bEnabled) {
		ResetSpace();
		return;
	}
	SecondsSinceReverbApplied += DeltaTime;
	FVector Listener;
	if (!GetListenerLocation(Listener)) return;

	TraceProbe(Tuning, Listener);
	SmoothSpace(Tuning, DeltaTime);
	CrowdAudio::FReverbTarget Target{ CrowdAudio::MapToReverb(SmoothedSpace, MakeSpaceMapping(Tuning)) };
	// Debug override: a fixed reverb whatever the space (still measured, for the readouts)
	if (SpaceOverride.bForceReverb) {
		Target.DecayTime = SpaceOverride.ForcedDecay;
		Target.Wet = SpaceOverride.ForcedWet;
	}
	ApplyReverb(Target, Tuning.Gain);
}

float UCrowdAudioSubsystem::UpdateIntensity(const UCrowdAudioSettings& Settings, float DeltaTime) {
	const bool bFresh{ GetWorld()->GetTimeSeconds() - LastScoreTime < StaleScoreTime };
	const auto Normalise = [&Settings](float InScore, float ScoreForFull) {
		return FMath::Pow(FMath::Clamp(InScore / ScoreForFull, 0.f, 1.f), Settings.IntensityExponent);
	};
	const float TargetIntensity{ bFresh ? Normalise(Score, Settings.ScoreForFull) : 0.f };
	const float TargetNear{ bFresh ? Normalise(NearScore, Settings.NearScoreForFull) : 0.f };

	// Fast rise, slow fall, so the sound doesn't jump when the camera flies around or agents walk past
	Intensity = CrowdAudio::StepToward(Intensity, TargetIntensity, DeltaTime, Settings.AttackTime, Settings.ReleaseTime);
	NearIntensity = CrowdAudio::StepToward(NearIntensity, TargetNear, DeltaTime, Settings.AttackTime, Settings.ReleaseTime);
	return TargetIntensity;
}

UAudioComponent* UCrowdAudioSubsystem::GetOrCreateAmbienceComponent(const UCrowdAudioSettings& Settings) {
	if (AudioComponent) return AudioComponent;
	USoundBase* Sound{ Settings.AmbienceSound.LoadSynchronous() };
	if (!Sound) return nullptr;
	// Non-spatial 2D sound that is not destroyed when it stops, so it can be restarted
	AudioComponent = UGameplayStatics::CreateSound2D(GetWorld(), Sound, 0.f, 1.f, 0.f, nullptr, false, false);
	if (!AudioComponent) return nullptr;
	// CreateSound2D makes it a UI sound, and UI sounds play on through the game pause: the crowd's ambience pauses with the
	// world, as the voices do
	AudioComponent->bIsUISound = false;
	// A 2D sound with no attenuation sends only its sound class's Default2DReverbSendAmount (0 by default) to the
	// reverb. Attenuation that neither attenuates nor spatialises keeps it 2D but gives it the full reverb send;
	// bAllowSpatialization has to be on, otherwise the component ignores its attenuation altogether.
	FSoundAttenuationSettings& Attenuation{ AudioComponent->AttenuationOverrides };
	Attenuation.bAttenuate = false;
	Attenuation.bSpatialize = false;
	EnableFullReverbSend(Attenuation);
	AudioComponent->bOverrideAttenuation = true;
	AudioComponent->bAllowSpatialization = true;
	return AudioComponent;
}

void UCrowdAudioSubsystem::StopSound() {
	if (AudioComponent && AudioComponent->IsPlaying()) AudioComponent->Stop();
}

void UCrowdAudioSubsystem::UpdateAmbience(const UCrowdAudioSettings& Settings, float TargetIntensity, float VoiceGain) {
	if (Intensity < Settings.SilenceThreshold && TargetIntensity < Settings.SilenceThreshold) {
		StopSound();
		return;
	}
	UAudioComponent* Component{ GetOrCreateAmbienceComponent(Settings) };
	if (!Component) return;

	// The nearest agents are also in the score, so the ambience dips a little in proportion to how many voices play.
	// VoiceGain / pool size is the audible fraction of the pool (0-1), so AmbienceDuck is the dip with every voice at full gain.
	const float Duck{ VoiceSlots.IsEmpty() ? 0.f : Settings.AmbienceDuck * VoiceGain / VoiceSlots.Num() };

	static const FName IntensityParam{ TEXT("Intensity") };
	static const FName NearIntensityParam{ TEXT("NearIntensity") };
	static const FName SpaceEnclosureParam{ TEXT("SpaceEnclosure") };
	static const FName SpaceSizeParam{ TEXT("SpaceSize") };
	Component->SetFloatParameter(IntensityParam, Intensity);
	Component->SetFloatParameter(NearIntensityParam, NearIntensity);
	// For a MetaSound that wants to shape the sound by the space too (the reverb itself is set by UpdateSpace)
	Component->SetFloatParameter(SpaceEnclosureParam, GetSpaceEnclosure());
	Component->SetFloatParameter(SpaceSizeParam, GetSpaceSize());
	Component->SetVolumeMultiplier(Settings.MasterVolume * (Settings.bScaleVolumeWithIntensity ? Intensity : 1.f) * (1.f - Duck));
	if (!Component->IsPlaying()) Component->Play();
}

void UCrowdAudioSubsystem::Tick(float DeltaTime) {
	const UCrowdAudioSettings& Settings{ *UCrowdAudioSettings::Get() };
	if (!Settings.bEnabled) {
		Intensity = NearIntensity = 0.f;
		StopSound();
		StopVoices();
		ResetSpace();
		return;
	}

#if !UE_BUILD_SHIPPING
	DrawDebug(Settings);
#endif

	const float VoiceGain{ UpdateVoices(Settings, DeltaTime) };
	const float TargetIntensity{ UpdateIntensity(Settings, DeltaTime) };
	// Before the ambience, which may stop for silence: the reverb is world-wide and follows the camera regardless
	UpdateSpace(GetSpaceTuning(), DeltaTime);
	UpdateAmbience(Settings, TargetIntensity, VoiceGain);
}
