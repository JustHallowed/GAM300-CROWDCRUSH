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
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"

namespace {
	// Scores (and voice candidates) older than this (s of world time) mean the crowd processor isn't running, e.g. no agents
	constexpr double StaleScoreTime{ 1.0 };

#if !UE_BUILD_SHIPPING
	TAutoConsoleVariable<int32> CVarCrowdAudioDebug(
		TEXT("crowd.audio.debug"), 0,
		TEXT("1 = draw the crowd audio radii around the camera (ambience and discrete voice acquire / release), a marker on every agent with a voice, and show the current score / intensity / active voices."),
		ECVF_Default);

	// DrawDebugHelpers has no solid sphere, so build a UV sphere mesh. The engine's debug mesh material is
	// probably single sided, so every triangle is added with both windings to be visible from inside the sphere.
	void DrawTranslucentSphere(const UWorld* World, const FVector& Centre, float Radius, const FColor& Color) {
		constexpr int32 Rings{ 12 };
		constexpr int32 Segments{ 24 };

		TArray<FVector> Verts;
		TArray<int32> Indices;
		Verts.Reserve((Rings + 1) * (Segments + 1));
		Indices.Reserve(Rings * Segments * 12);

		for (int32 Ring{}; Ring <= Rings; ++Ring) {
			const float Phi{ UE_PI * Ring / Rings };
			for (int32 Segment{}; Segment <= Segments; ++Segment) {
				const float Theta{ 2.f * UE_PI * Segment / Segments };
				Verts.Add(Centre + Radius * FVector(FMath::Sin(Phi) * FMath::Cos(Theta), FMath::Sin(Phi) * FMath::Sin(Theta), FMath::Cos(Phi)));
			}
		}

		const auto AddTriangle = [&Indices](int32 A, int32 B, int32 C) {
			Indices.Add(A); Indices.Add(B); Indices.Add(C);
			Indices.Add(A); Indices.Add(C); Indices.Add(B);
		};
		for (int32 Ring{}; Ring < Rings; ++Ring) {
			for (int32 Segment{}; Segment < Segments; ++Segment) {
				const int32 A{ Ring * (Segments + 1) + Segment };
				const int32 B{ A + Segments + 1 };
				AddTriangle(A, B, A + 1);
				AddTriangle(A + 1, B, B + 1);
			}
		}
		DrawDebugMesh(World, Verts, Indices, Color, false, -1.f, SDPG_World);
	}
#endif
}

bool UCrowdAudioSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UCrowdAudioSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdAudioSubsystem, STATGROUP_Tickables);
}

void UCrowdAudioSubsystem::Deinitialize() {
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

#if !UE_BUILD_SHIPPING
void UCrowdAudioSubsystem::DrawDebug(const UCrowdAudioSettings& Settings) const {
	FVector Listener;
	if (!GetListenerLocation(Listener)) return;

	// Translucent solid sphere (alpha 40 / 255) plus a faint wireframe so the outline reads from outside and inside
	DrawTranslucentSphere(GetWorld(), Listener, Settings.Radius * 100.f, FColor(0, 255, 255, 40));
	DrawTranslucentSphere(GetWorld(), Listener, Settings.NearRadius * 100.f, FColor(255, 160, 0, 60));
	DrawDebugSphere(GetWorld(), Listener, Settings.Radius * 100.f, 24, FColor::Cyan, false, -1.f, SDPG_World, 2.f);
	DrawDebugSphere(GetWorld(), Listener, Settings.NearRadius * 100.f, 16, FColor::Orange, false, -1.f, SDPG_World, 2.f);

	const bool bVoices{ WantsDiscreteCandidates() };
	if (bVoices) {
		// Acquire radius (green) and release radius (dark green), then a marker above every agent with a voice:
		// bright when fully faded in, dark while fading
		const float Acquire{ Settings.DiscreteRadius * 100.f };
		DrawDebugSphere(GetWorld(), Listener, Acquire, 16, FColor::Green, false, -1.f, SDPG_World, 1.f);
		DrawDebugSphere(GetWorld(), Listener, Acquire * Settings.DiscreteReleaseScale, 16, FColor(0, 110, 0), false, -1.f, SDPG_World, 1.f);
		for (int32 i{}; i < VoiceSlots.Num(); ++i) {
			const UAudioComponent* Component{ VoiceComponents.IsValidIndex(i) ? VoiceComponents[i].Get() : nullptr };
			if (!VoiceSlots[i].Entity.IsSet() || !Component) continue;
			const FColor Color{ FMath::Lerp(FLinearColor(0.05f, 0.05f, 0.05f), FLinearColor::Green, VoiceSlots[i].Gain).ToFColor(true) };
			const FVector Location{ Component->GetComponentLocation() };
			DrawDebugLine(GetWorld(), Location, Location + FVector(0., 0., 200.), Color, false, -1.f, SDPG_World, 2.f);
			DrawDebugSphere(GetWorld(), Location + FVector(0., 0., 200.), 15.f, 8, Color, false, -1.f, SDPG_World, 2.f);
		}
	}

	if (GEngine) {
		const FString Voices{ bVoices ? FString::Printf(TEXT("  voices %d/%d"), GetNumActiveVoices(), VoiceSlots.Num()) : FString() };
		// Fixed key: the message is replaced every frame instead of stacking up
		GEngine->AddOnScreenDebugMessage(uint64(0xC20D0A), 0.f, FColor::Cyan,
			FString::Printf(TEXT("Crowd audio  score %.1f (near %.1f)  intensity %.2f (near %.2f)  radius %.0f m / near %.0f m%s"),
				Score, NearScore, Intensity, NearIntensity, Settings.Radius, Settings.NearRadius, *Voices));
	}
}
#endif

void UCrowdAudioSubsystem::StopSound() {
	if (AudioComponent && AudioComponent->IsPlaying()) AudioComponent->Stop();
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

void UCrowdAudioSubsystem::Tick(float DeltaTime) {
	const UCrowdAudioSettings* Settings{ UCrowdAudioSettings::Get() };
	if (!Settings->bEnabled) {
		Intensity = NearIntensity = 0.f;
		StopSound();
		StopVoices();
		return;
	}

#if !UE_BUILD_SHIPPING
	if (CVarCrowdAudioDebug.GetValueOnGameThread() != 0) DrawDebug(*Settings);
#endif

	const float VoiceGain{ UpdateVoices(*Settings, DeltaTime) };

	const bool bFresh{ GetWorld()->GetTimeSeconds() - LastScoreTime < StaleScoreTime };
	const auto Normalise = [Settings](float InScore, float ScoreForFull) {
		return FMath::Pow(FMath::Clamp(InScore / ScoreForFull, 0.f, 1.f), Settings->IntensityExponent);
	};
	const float TargetIntensity{ bFresh ? Normalise(Score, Settings->ScoreForFull) : 0.f };
	const float TargetNear{ bFresh ? Normalise(NearScore, Settings->NearScoreForFull) : 0.f };

	// Fast rise, slow fall, so the sound doesn't jump when the camera flies around or agents walk past
	const auto Follow = [Settings, DeltaTime](float Current, float Target) {
		const float TimeConstant{ Target > Current ? Settings->AttackTime : Settings->ReleaseTime };
		return Current + (Target - Current) * (1.f - FMath::Exp(-DeltaTime / TimeConstant));
	};
	Intensity = Follow(Intensity, TargetIntensity);
	NearIntensity = Follow(NearIntensity, TargetNear);

	if (Intensity < Settings->SilenceThreshold && TargetIntensity < Settings->SilenceThreshold) {
		StopSound();
		return;
	}

	if (!AudioComponent) {
		USoundBase* Sound{ Settings->AmbienceSound.LoadSynchronous() };
		if (!Sound) return;
		// Non-spatial 2D sound that is not destroyed when it stops, so it can be restarted
		AudioComponent = UGameplayStatics::CreateSound2D(GetWorld(), Sound, 0.f, 1.f, 0.f, nullptr, false, false);
		if (!AudioComponent) return;
	}

	// The nearest agents are also in the score, so the ambience dips a little in proportion to how many voices play.
	// VoiceGain / pool size is the audible fraction of the pool (0-1), so AmbienceDuck is the dip with every voice at full gain.
	const float Duck{ VoiceSlots.IsEmpty() ? 0.f : Settings->AmbienceDuck * VoiceGain / VoiceSlots.Num() };

	AudioComponent->SetFloatParameter(TEXT("Intensity"), Intensity);
	AudioComponent->SetFloatParameter(TEXT("NearIntensity"), NearIntensity);
	AudioComponent->SetVolumeMultiplier(Settings->MasterVolume * (Settings->bScaleVolumeWithIntensity ? Intensity : 1.f) * (1.f - Duck));
	if (!AudioComponent->IsPlaying()) AudioComponent->Play();
}
