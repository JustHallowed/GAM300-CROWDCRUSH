#include "CrowdAudioSpace.h"
#include "Curves/RichCurve.h"

namespace CrowdAudio {
	namespace {
		bool HasKeys(const FRichCurve* Curve) {
			return Curve && Curve->GetNumKeys() > 0;
		}
	}

	FSpaceTuning ClampSpaceTuning(const FSpaceTuning& Tuning) {
		FSpaceTuning Clamped{ Tuning };
		Clamped.HorizontalRays = FMath::Clamp(Tuning.HorizontalRays, 1, 64);
		Clamped.RaysPerTick = FMath::Clamp(Tuning.RaysPerTick, 1, 65);
		Clamped.ProbeRadius = FMath::Max(Tuning.ProbeRadius, 2.f);
		Clamped.SmallSize = FMath::Max(Tuning.SmallSize, 0.f);
		Clamped.LargeSize = FMath::Max(Tuning.LargeSize, 0.f);
		Clamped.MinDecay = FMath::Clamp(Tuning.MinDecay, 0.1f, 20.f);
		Clamped.MaxDecay = FMath::Clamp(Tuning.MaxDecay, 0.1f, 20.f);
		Clamped.MaxWet = FMath::Clamp(Tuning.MaxWet, 0.f, 1.f);
		Clamped.AttackTime = FMath::Max(Tuning.AttackTime, 0.f);
		Clamped.ReleaseTime = FMath::Max(Tuning.ReleaseTime, 0.f);
		Clamped.Gain = FMath::Clamp(Tuning.Gain, 0.f, 1.f);
		Clamped.OpenDecayEnclosure = FMath::Clamp(Tuning.OpenDecayEnclosure, 0.f, 1.f);
		Clamped.SmallDecayHFRatio = FMath::Clamp(Tuning.SmallDecayHFRatio, MinDecayHFRatio, MaxDecayHFRatio);
		Clamped.LargeDecayHFRatio = FMath::Clamp(Tuning.LargeDecayHFRatio, MinDecayHFRatio, MaxDecayHFRatio);
		Clamped.OpenDensity = FMath::Clamp(Tuning.OpenDensity, 0.f, 1.f);
		Clamped.EnclosedDensity = FMath::Clamp(Tuning.EnclosedDensity, 0.f, 1.f);
		Clamped.OpenDiffusion = FMath::Clamp(Tuning.OpenDiffusion, 0.f, 1.f);
		Clamped.EnclosedDiffusion = FMath::Clamp(Tuning.EnclosedDiffusion, 0.f, 1.f);
		Clamped.ReflectionsMaxGain = FMath::Clamp(Tuning.ReflectionsMaxGain, 0.f, MaxReflectionsGain);
		Clamped.ReflectionsMaxDelay = FMath::Clamp(Tuning.ReflectionsMaxDelay, 0.f, MaxReflectionsDelay);
		Clamped.ReverbPriority = FMath::Max(Tuning.ReverbPriority, 0.f);
		Clamped.ReverbFadeTime = FMath::Max(Tuning.ReverbFadeTime, 0.f);
		Clamped.OpenSkyEnclosure = FMath::Clamp(Tuning.OpenSkyEnclosure, 0.f, 1.f);
		Clamped.MaxListenerHeight = FMath::Max(Tuning.MaxListenerHeight, 0.f);
		Clamped.EarHeight = FMath::Max(Tuning.EarHeight, 0.f);
		return Clamped;
	}

	FVector ProbeDirection(int32 Index, int32 NumHorizontal) {
		if (NumHorizontal <= 0 || Index >= NumHorizontal) return FVector::UpVector;
		const float Yaw{ 2.f * UE_PI * Index / NumHorizontal };
		return FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.f);
	}

	FVector ProbeOrigin(const FVector& Listener, float FloorDistance, float MaxHeight, float Ear) {
		if (FloorDistance < 0.f || FloorDistance <= MaxHeight) return Listener;
		return Listener - FVector(0., 0., FloorDistance - Ear);
	}

	FSpaceProbe SummariseProbe(TConstArrayView<float> Horizontal, float Ceiling, float MaxDistance, float OpenSky) {
		FSpaceProbe Probe;
		Probe.bCeiling = Ceiling >= 0.f && Ceiling < MaxDistance;
		Probe.NearestWall = MaxDistance;
		if (Horizontal.IsEmpty()) {
			Probe.Size = MaxDistance;
			return Probe;
		}

		TArray<float, TInlineAllocator<64>> Distances;
		Distances.Reserve(Horizontal.Num());
		for (const float Distance : Horizontal) {
			const bool bHit{ Distance >= 0.f && Distance < MaxDistance };
			Distances.Add(bHit ? Distance : MaxDistance);
			if (bHit) ++Probe.HorizontalHits;
		}
		Distances.Sort();
		const int32 Middle{ Distances.Num() / 2 };

		const float HitFraction{ float(Probe.HorizontalHits) / Horizontal.Num() };
		const float SkyScale{ Probe.bCeiling ? 1.f : FMath::Lerp(OpenSky, 1.f, FMath::Clamp(HitFraction * 2.f - 1.f, 0.f, 1.f)) };

		Probe.Size = Distances.Num() % 2 ? Distances[Middle] : 0.5f * (Distances[Middle - 1] + Distances[Middle]);
		Probe.NearestWall = Distances[0];
		Probe.Enclosure = HitFraction * SkyScale;
		return Probe;
	}

	FSpaceMapping MakeSpaceMapping(const FSpaceTuning& Tuning) {
		const float Radius{ Tuning.ProbeRadius * 100.f };
		FSpaceMapping Mapping;
		Mapping.SmallSize = FMath::Min(FMath::Min(Tuning.SmallSize, Tuning.LargeSize) * 100.f, Radius);
		Mapping.LargeSize = FMath::Min(FMath::Max(Tuning.SmallSize, Tuning.LargeSize) * 100.f, Radius);
		Mapping.MinDecay = FMath::Min(Tuning.MinDecay, Tuning.MaxDecay);
		Mapping.MaxDecay = FMath::Max(Tuning.MinDecay, Tuning.MaxDecay);
		Mapping.MaxWet = FMath::Clamp(Tuning.MaxWet, 0.f, 1.f);
		Mapping.Gain = Tuning.Gain;
		Mapping.OpenDecayEnclosure = Tuning.OpenDecayEnclosure;
		Mapping.SizeToDecayCurve = Tuning.SizeToDecayCurve;
		Mapping.EnclosureToWetCurve = Tuning.EnclosureToWetCurve;
		Mapping.SmallDecayHFRatio = Tuning.SmallDecayHFRatio;
		Mapping.LargeDecayHFRatio = Tuning.LargeDecayHFRatio;
		Mapping.OpenDensity = Tuning.OpenDensity;
		Mapping.EnclosedDensity = Tuning.EnclosedDensity;
		Mapping.OpenDiffusion = Tuning.OpenDiffusion;
		Mapping.EnclosedDiffusion = Tuning.EnclosedDiffusion;
		Mapping.bEarlyReflections = Tuning.bEarlyReflections;
		Mapping.ReflectionsMaxGain = Tuning.ReflectionsMaxGain;
		Mapping.ReflectionsMaxDelay = Tuning.ReflectionsMaxDelay;
		return Mapping;
	}

	FReverbTarget MapToReverb(const FSpaceProbe& Probe, const FSpaceMapping& Mapping) {
		const float Range{ Mapping.LargeSize - Mapping.SmallSize };
		const float Enclosure{ FMath::Clamp(Probe.Enclosure, 0.f, 1.f) };
		FReverbTarget Target;
		// Equal sizes (e.g. both capped at the probe radius) switch at that size instead of dividing by zero
		Target.SizeAlpha = Range > UE_KINDA_SMALL_NUMBER
			? FMath::Clamp((Probe.Size - Mapping.SmallSize) / Range, 0.f, 1.f)
			: (Probe.Size >= Mapping.LargeSize ? 1.f : 0.f);

		float Decay{ HasKeys(Mapping.SizeToDecayCurve)
			? Mapping.SizeToDecayCurve->Eval(Probe.Size / 100.f)
			: FMath::Lerp(Mapping.MinDecay, Mapping.MaxDecay, Target.SizeAlpha) };
		// Open air measures as the biggest room there is (every ray at the probe radius), but has no tail at all
		if (Mapping.OpenDecayEnclosure > UE_KINDA_SMALL_NUMBER) {
			Decay = FMath::Lerp(FMath::Min(Mapping.MinDecay, Decay), Decay, FMath::Clamp(Enclosure / Mapping.OpenDecayEnclosure, 0.f, 1.f));
		}
		// The range UReverbEffect allows, whatever a curve gives
		Target.DecayTime = FMath::Clamp(Decay, 0.1f, 20.f);

		Target.Wet = HasKeys(Mapping.EnclosureToWetCurve)
			? FMath::Clamp(Mapping.EnclosureToWetCurve->Eval(Enclosure), 0.f, 1.f)
			: Mapping.MaxWet * Enclosure;

		Target.Gain = Mapping.Gain;
		Target.DecayHFRatio = FMath::Lerp(Mapping.SmallDecayHFRatio, Mapping.LargeDecayHFRatio, Target.SizeAlpha);
		Target.Density = FMath::Lerp(Mapping.OpenDensity, Mapping.EnclosedDensity, Enclosure);
		Target.Diffusion = FMath::Lerp(Mapping.OpenDiffusion, Mapping.EnclosedDiffusion, Enclosure);

		Target.bEarlyReflections = Mapping.bEarlyReflections;
		if (Target.bEarlyReflections) {
			Target.ReflectionsGain = Mapping.ReflectionsMaxGain * Enclosure;
			// To the nearest wall and back
			Target.ReflectionsDelay = FMath::Clamp(2.f * FMath::Max(Probe.NearestWall, 0.f) / SpeedOfSound, 0.f, Mapping.ReflectionsMaxDelay);
		}
		return Target;
	}

	bool ShouldApplyReverb(bool bActive, float SecondsSinceApplied, const FReverbTarget& Applied, const FReverbTarget& Target) {
		if (!bActive) return true;
		const auto Differs = [](float A, float B, float MinChange) { return FMath::Abs(A - B) > MinChange; };
		const bool bChanged{ Differs(Target.Wet, Applied.Wet, ReverbMinWetChange)
			|| Differs(Target.DecayTime, Applied.DecayTime, ReverbMinDecayChange)
			|| Differs(Target.Gain, Applied.Gain, ReverbMinGainChange)
			|| Differs(Target.DecayHFRatio, Applied.DecayHFRatio, ReverbMinHFRatioChange)
			|| Differs(Target.Density, Applied.Density, ReverbMinDensityChange)
			|| Differs(Target.Diffusion, Applied.Diffusion, ReverbMinDiffusionChange)
			|| Target.bEarlyReflections != Applied.bEarlyReflections
			|| Differs(Target.ReflectionsGain, Applied.ReflectionsGain, ReverbMinReflectionsGainChange)
			|| Differs(Target.ReflectionsDelay, Applied.ReflectionsDelay, ReverbMinReflectionsDelayChange) };
		return SecondsSinceApplied >= (bChanged ? ReverbUpdateInterval : ReverbRefreshInterval);
	}
}
