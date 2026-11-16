// Debug view of UCrowdAudioSubsystem (console crowd.audio.debug 1). Not compiled into Shipping.
#include "CrowdAudioSubsystem.h"

#if !UE_BUILD_SHIPPING
#include "CrowdAudioSettings.h"
#include "Components/AudioComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

namespace {
	TAutoConsoleVariable<int32> CVarCrowdAudioDebug(
		TEXT("crowd.audio.debug"), 0,
		TEXT("1 = draw the crowd audio radii around the camera (ambience and discrete voice acquire / release), a marker on every agent with a voice and the space-probe rays, and show the current score / intensity / active voices and the measured space / reverb."),
		ECVF_Default);

	// Fixed keys: the on-screen messages are replaced every frame instead of stacking up
	constexpr uint64 CrowdReadoutKey{ 0xC20D0A };
	constexpr uint64 SpaceReadoutKey{ 0xC20D0B };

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
}

void UCrowdAudioSubsystem::DrawDebug(const UCrowdAudioSettings& Settings) const {
	if (CVarCrowdAudioDebug.GetValueOnGameThread() == 0) return;
	FVector Listener;
	if (!GetListenerLocation(Listener)) return;

	DrawDebugAmbienceRadii(Settings, Listener);
	if (WantsDiscreteCandidates()) DrawDebugVoices(Settings, Listener);
	const CrowdAudio::FSpaceTuning Tuning{ GetSpaceTuning() };
	if (Tuning.bEnabled) DrawDebugSpaceRays(Tuning, Listener);
	DrawDebugReadouts(Settings);
}

void UCrowdAudioSubsystem::DrawDebugAmbienceRadii(const UCrowdAudioSettings& Settings, const FVector& Listener) const {
	// Translucent solid sphere (alpha 40 / 255) plus a faint wireframe so the outline reads from outside and inside
	DrawTranslucentSphere(GetWorld(), Listener, Settings.Radius * 100.f, FColor(0, 255, 255, 40));
	DrawTranslucentSphere(GetWorld(), Listener, Settings.NearRadius * 100.f, FColor(255, 160, 0, 60));
	DrawDebugSphere(GetWorld(), Listener, Settings.Radius * 100.f, 24, FColor::Cyan, false, -1.f, SDPG_World, 2.f);
	DrawDebugSphere(GetWorld(), Listener, Settings.NearRadius * 100.f, 16, FColor::Orange, false, -1.f, SDPG_World, 2.f);
}

void UCrowdAudioSubsystem::DrawDebugVoices(const UCrowdAudioSettings& Settings, const FVector& Listener) const {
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

void UCrowdAudioSubsystem::DrawDebugSpaceRays(const CrowdAudio::FSpaceTuning& Tuning, const FVector& Listener) const {
	if (ProbeDistances.Num() < 2) return;
	// Green where a ray hit something (with a dot on the hit), red where it reached the probe radius, a short magenta
	// stub where it started inside geometry (counted as no hit). Traced from ProbeOriginLocation, with a yellow line
	// down to it when the camera is high above the floor.
	const int32 NumHorizontal{ ProbeDistances.Num() - 1 };
	const float MaxDistance{ Tuning.ProbeRadius * 100.f };
	if (bProbeFromFloor) DrawDebugLine(GetWorld(), Listener, ProbeOriginLocation, FColor::Yellow, false, -1.f, SDPG_World, 1.f);
	for (int32 Ray{}; Ray < ProbeDistances.Num(); ++Ray) {
		const float Distance{ ProbeDistances[Ray] };
		const FVector Direction{ CrowdAudio::ProbeDirection(Ray, NumHorizontal) };
		if (Distance >= 0.f) {
			const FVector HitPoint{ ProbeOriginLocation + Direction * Distance };
			DrawDebugLine(GetWorld(), ProbeOriginLocation, HitPoint, FColor::Green, false, -1.f, SDPG_World, 1.f);
			DrawDebugPoint(GetWorld(), HitPoint, 8.f, FColor::Green, false, -1.f, SDPG_World);
		} else if (Distance == CrowdAudio::ProbeStartedInside) {
			DrawDebugLine(GetWorld(), ProbeOriginLocation, ProbeOriginLocation + Direction * 50.f, FColor::Magenta, false, -1.f, SDPG_World, 3.f);
		} else {
			DrawDebugLine(GetWorld(), ProbeOriginLocation, ProbeOriginLocation + Direction * MaxDistance, FColor::Red, false, -1.f, SDPG_World, 1.f);
		}
	}
}

void UCrowdAudioSubsystem::DrawDebugReadouts(const UCrowdAudioSettings& Settings) const {
	if (!GEngine) return;

	const FString Voices{ WantsDiscreteCandidates() ? FString::Printf(TEXT("  voices %d/%d"), GetNumActiveVoices(), VoiceSlots.Num()) : FString() };
	GEngine->AddOnScreenDebugMessage(CrowdReadoutKey, 0.f, FColor::Cyan,
		FString::Printf(TEXT("Crowd audio  score %.1f (near %.1f)  intensity %.2f (near %.2f)  radius %.0f m / near %.0f m%s"),
			Score, NearScore, Intensity, NearIntensity, Settings.Radius, Settings.NearRadius, *Voices));

	FString Space{ TEXT("Space reverb  off") };
	if (GetSpaceTuning().bEnabled && ProbeDistances.Num() > 1) {
		// The latest measurement (hits, ceiling), then the smoothed space and the reverb last sent to the engine
		const int32 NumHorizontal{ ProbeDistances.Num() - 1 };
		const FString CeilingText{ MeasuredSpace.bCeiling
			? FString::Printf(TEXT("ceiling %.1f m"), ProbeDistances[NumHorizontal] / 100.f) : FString(TEXT("no ceiling")) };
		const FString Reflections{ AppliedReverb.bEarlyReflections
			? FString::Printf(TEXT("reflections %.2f after %.0f ms"), AppliedReverb.ReflectionsGain, AppliedReverb.ReflectionsDelay * 1000.f)
			: FString(TEXT("no reflections")) };
		Space = FString::Printf(TEXT("Space reverb  hits %d/%d, %s%s  ->  enclosure %.2f, size %.1f m (%.0f%% small..large), nearest wall %.1f m  ->  decay %.1f s, wet %.2f, gain %.2f, HF ratio %.2f, density %.2f, diffusion %.2f, %s"),
			MeasuredSpace.HorizontalHits, NumHorizontal, *CeilingText, bProbeFromFloor ? TEXT(", probing from the floor below") : TEXT(""),
			SmoothedSpace.Enclosure, GetSpaceSize(), AppliedReverb.SizeAlpha * 100.f, GetSpaceNearestWall(), AppliedReverb.DecayTime, AppliedReverb.Wet,
			AppliedReverb.Gain, AppliedReverb.DecayHFRatio, AppliedReverb.Density, AppliedReverb.Diffusion, *Reflections);
	}
	// So a debug override isn't mistaken for the project tuning
	if (SpaceOverride.bOverrideTuning) Space += TEXT("  [tuning overridden]");
	if (SpaceOverride.bForceReverb) Space += TEXT("  [reverb forced]");
	GEngine->AddOnScreenDebugMessage(SpaceReadoutKey, 0.f, FColor::Cyan, Space);
}
#endif
