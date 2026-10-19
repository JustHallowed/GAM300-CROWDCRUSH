#include "CrowdAudioSubsystem.h"
#include "CrowdAudioSettings.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"

namespace {
	// Scores older than this (s of world time) mean the crowd processor isn't running, e.g. no agents
	constexpr double StaleScoreTime{ 1.0 };

#if !UE_BUILD_SHIPPING
	TAutoConsoleVariable<int32> CVarCrowdAudioDebug(
		TEXT("crowd.audio.debug"), 0,
		TEXT("1 = draw the crowd audio radii around the camera and show the current score / intensity."),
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

#if !UE_BUILD_SHIPPING
void UCrowdAudioSubsystem::DrawDebug(const UCrowdAudioSettings& Settings) const {
	FVector Listener;
	if (!GetListenerLocation(Listener)) return;

	// Translucent solid sphere (alpha 40 / 255) plus a faint wireframe so the outline reads from outside and inside
	DrawTranslucentSphere(GetWorld(), Listener, Settings.Radius * 100.f, FColor(0, 255, 255, 40));
	DrawTranslucentSphere(GetWorld(), Listener, Settings.NearRadius * 100.f, FColor(255, 160, 0, 60));
	DrawDebugSphere(GetWorld(), Listener, Settings.Radius * 100.f, 24, FColor::Cyan, false, -1.f, SDPG_World, 2.f);
	DrawDebugSphere(GetWorld(), Listener, Settings.NearRadius * 100.f, 16, FColor::Orange, false, -1.f, SDPG_World, 2.f);

	if (GEngine) {
		// Fixed key: the message is replaced every frame instead of stacking up
		GEngine->AddOnScreenDebugMessage(uint64(0xC20D0A), 0.f, FColor::Cyan,
			FString::Printf(TEXT("Crowd audio  score %.1f (near %.1f)  intensity %.2f (near %.2f)  radius %.0f m / near %.0f m"),
				Score, NearScore, Intensity, NearIntensity, Settings.Radius, Settings.NearRadius));
	}
}
#endif

void UCrowdAudioSubsystem::StopSound() {
	if (AudioComponent && AudioComponent->IsPlaying()) AudioComponent->Stop();
}

void UCrowdAudioSubsystem::Tick(float DeltaTime) {
	const UCrowdAudioSettings* Settings{ UCrowdAudioSettings::Get() };
	if (!Settings->bEnabled) {
		Intensity = NearIntensity = 0.f;
		StopSound();
		return;
	}

#if !UE_BUILD_SHIPPING
	if (CVarCrowdAudioDebug.GetValueOnGameThread() != 0) DrawDebug(*Settings);
#endif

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

	AudioComponent->SetFloatParameter(TEXT("Intensity"), Intensity);
	AudioComponent->SetFloatParameter(TEXT("NearIntensity"), NearIntensity);
	AudioComponent->SetVolumeMultiplier(Settings->MasterVolume * (Settings->bScaleVolumeWithIntensity ? Intensity : 1.f));
	if (!AudioComponent->IsPlaying()) AudioComponent->Play();
}
