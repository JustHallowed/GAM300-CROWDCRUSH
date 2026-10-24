#include "CrowdAudioSpace.h"

namespace CrowdAudio {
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
		return Clamped;
	}

	FVector ProbeDirection(int32 Index, int32 NumHorizontal) {
		if (NumHorizontal <= 0 || Index >= NumHorizontal) return FVector::UpVector;
		const float Yaw{ 2.f * UE_PI * Index / NumHorizontal };
		return FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.f);
	}

	FVector ProbeOrigin(const FVector& Listener, float FloorDistance) {
		if (FloorDistance < 0.f || FloorDistance <= MaxListenerHeight) return Listener;
		return Listener - FVector(0., 0., FloorDistance - EarHeight);
	}

	FSpaceProbe SummariseProbe(TConstArrayView<float> Horizontal, float Ceiling, float MaxDistance) {
		FSpaceProbe Probe;
		Probe.bCeiling = Ceiling >= 0.f && Ceiling < MaxDistance;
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
		const float SkyScale{ Probe.bCeiling ? 1.f : FMath::Lerp(OpenSkyEnclosure, 1.f, FMath::Clamp(HitFraction * 2.f - 1.f, 0.f, 1.f)) };

		Probe.Size = Distances.Num() % 2 ? Distances[Middle] : 0.5f * (Distances[Middle - 1] + Distances[Middle]);
		Probe.Enclosure = HitFraction * SkyScale;
		return Probe;
	}

	FSpaceMapping MakeSpaceMapping(float SmallSizeM, float LargeSizeM, float ProbeRadiusM, float MinDecay, float MaxDecay, float MaxWet) {
		const float Radius{ ProbeRadiusM * 100.f };
		FSpaceMapping Mapping;
		Mapping.SmallSize = FMath::Min(FMath::Min(SmallSizeM, LargeSizeM) * 100.f, Radius);
		Mapping.LargeSize = FMath::Min(FMath::Max(SmallSizeM, LargeSizeM) * 100.f, Radius);
		Mapping.MinDecay = FMath::Min(MinDecay, MaxDecay);
		Mapping.MaxDecay = FMath::Max(MinDecay, MaxDecay);
		Mapping.MaxWet = FMath::Clamp(MaxWet, 0.f, 1.f);
		return Mapping;
	}

	FReverbTarget MapToReverb(const FSpaceProbe& Probe, const FSpaceMapping& Mapping) {
		const float Range{ Mapping.LargeSize - Mapping.SmallSize };
		FReverbTarget Target;
		// Equal sizes (e.g. both capped at the probe radius) switch at that size instead of dividing by zero
		Target.SizeAlpha = Range > UE_KINDA_SMALL_NUMBER
			? FMath::Clamp((Probe.Size - Mapping.SmallSize) / Range, 0.f, 1.f)
			: (Probe.Size >= Mapping.LargeSize ? 1.f : 0.f);
		Target.DecayTime = FMath::Lerp(Mapping.MinDecay, Mapping.MaxDecay, Target.SizeAlpha);
		Target.Wet = Mapping.MaxWet * FMath::Clamp(Probe.Enclosure, 0.f, 1.f);
		return Target;
	}

	bool ShouldApplyReverb(bool bActive, float SecondsSinceApplied, const FReverbTarget& Applied, const FReverbTarget& Target) {
		if (!bActive) return true;
		const bool bChanged{ FMath::Abs(Target.Wet - Applied.Wet) > ReverbMinWetChange
			|| FMath::Abs(Target.DecayTime - Applied.DecayTime) > ReverbMinDecayChange };
		return SecondsSinceApplied >= (bChanged ? ReverbUpdateInterval : ReverbRefreshInterval);
	}
}
