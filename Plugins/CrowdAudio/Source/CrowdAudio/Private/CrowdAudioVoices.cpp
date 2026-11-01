#include "CrowdAudioVoices.h"

namespace CrowdAudio {
	namespace {
		// Max-heap order: the worst kept candidate is on top. TArray's heap puts the element the predicate orders
		// first on top, so "greater" (not "less") gives a max-heap; the top is then the one a newcomer must beat.
		const auto CandidateWorseFirst = [](const FCandidate& A, const FCandidate& B) { return A.RankKey > B.RankKey; };
	}

	double RankKey(double DistanceSquared, bool bVoiced, float Stickiness) {
		// Squared, because the key is a squared distance: Stickiness 0.8 then means "ranks like 0.8x the distance"
		return bVoiced ? DistanceSquared * FMath::Square(double(FMath::Clamp(Stickiness, 0.f, 1.f))) : DistanceSquared;
	}

	bool IsVoiceCandidate(double DistanceSquared, bool bVoiced, double AcquireSquared, double ReleaseSquared) {
		return DistanceSquared < (bVoiced ? ReleaseSquared : AcquireSquared);
	}

	void InsertNearest(TArray<FCandidate>& Heap, const FCandidate& Candidate, int32 MaxCount) {
		if (MaxCount <= 0) return;
		if (Heap.Num() < MaxCount) {
			Heap.HeapPush(Candidate, CandidateWorseFirst);
			return;
		}
		// Most agents stop here, after one comparison. >= so on a tie the one already kept stays and equal agents don't swap.
		if (Candidate.RankKey >= Heap.HeapTop().RankKey) return;
		Heap.HeapPopDiscard(CandidateWorseFirst, EAllowShrinking::No);
		Heap.HeapPush(Candidate, CandidateWorseFirst);
	}

	void FinishNearest(TArray<FCandidate>& Heap) {
		Heap.Sort([](const FCandidate& A, const FCandidate& B) { return A.RankKey < B.RankKey; });
	}

	void AssignVoices(TArray<FVoiceSlot>& Slots, TConstArrayView<FCandidate> Candidates) {
		for (FVoiceSlot& Slot : Slots) Slot.bWanted = false;

		// First keep every agent that already has a slot on it, so a newcomer can't take it in the second pass
		// 32 = the MaxDiscreteVoices clamp, so this never allocates
		TArray<bool, TInlineAllocator<32>> Placed;
		Placed.SetNumZeroed(Candidates.Num());
		for (int32 c{}; c < Candidates.Num(); ++c) {
			const FCandidate& Candidate{ Candidates[c] };
			FVoiceSlot* Slot{ Slots.FindByPredicate([&Candidate](const FVoiceSlot& S) { return S.Entity.IsSet() && S.Entity == Candidate.Entity; }) };
			if (!Slot) continue;
			Slot->bWanted = true;
			Slot->From = Slot->To;
			Slot->To = Candidate.Location;
			// Half way to the new sample: evens out speed jitter between samples so the footstep cadence doesn't wobble
			Slot->Speed = 0.5f * (Slot->Speed + Candidate.Speed);
			Placed[c] = true;
		}

		for (int32 c{}; c < Candidates.Num(); ++c) {
			if (Placed[c]) continue;

			// A free slot, otherwise the quietest one that has nearly faded out (taking a loud one would cut it off).
			// None: this and every later newcomer waits for a later sample, when a slot has freed or faded further.
			FVoiceSlot* Best{};
			for (FVoiceSlot& Slot : Slots) {
				if (!Slot.Entity.IsSet()) {
					Best = &Slot;
					break;
				}
				if (!Slot.bWanted && Slot.Gain < MaxStealGain && (!Best || Slot.Gain < Best->Gain)) Best = &Slot;
			}
			if (!Best) break;

			const FCandidate& Candidate{ Candidates[c] };
			// Full reset: Gain 0, so a stolen slot fades in from silence instead of jumping to the old voice's gain
			*Best = FVoiceSlot{};
			Best->Entity = Candidate.Entity;
			Best->From = Best->To = Candidate.Location;
			Best->Speed = Candidate.Speed;
			Best->bWanted = true;
			Best->bNeedsStart = true;
		}
	}

	float StepGain(float Gain, bool bWanted, float FadeInTime, float FadeOutTime, float DeltaTime) {
		const float Target{ bWanted ? 1.f : 0.f };
		const float FadeTime{ bWanted ? FadeInTime : FadeOutTime };
		if (FadeTime <= 0.f) return Target;
		const float Step{ DeltaTime / FadeTime };
		return bWanted ? FMath::Min(Gain + Step, 1.f) : FMath::Max(Gain - Step, 0.f);
	}

	float StepToward(float Current, float Target, float DeltaTime, float Attack, float Release) {
		const float TimeConstant{ Target > Current ? Attack : Release };
		if (TimeConstant <= 0.f) return Target;
		return Current + (Target - Current) * (1.f - FMath::Exp(-DeltaTime / TimeConstant));
	}

	int32 AdvanceStepPhase(float& Phase, float Speed, float MinSpeed, float Stride, float DeltaTime) {
		if (Stride <= 0.f || DeltaTime <= 0.f || Speed < MinSpeed || Speed <= 0.f) return 0;
		// Phase counts strides: the whole part is the steps taken, the fraction carries over, so the cadence follows
		// distance walked and doesn't depend on the frame rate
		Phase += Speed * DeltaTime / Stride;
		const int32 Steps{ FMath::FloorToInt32(Phase) };
		Phase -= float(Steps);
		return Steps;
	}

	int32 PickOtherIndex(int32 Last, int32 Num, float Random01) {
		if (Num <= 0) return INDEX_NONE;
		if (Num == 1) return 0;
		// Pick among the others, then skip over Last. The Min keeps Random01 = 1 from landing one past the end.
		const bool bHasLast{ Last >= 0 && Last < Num };
		const int32 Choices{ bHasLast ? Num - 1 : Num };
		int32 Index{ FMath::Min(FMath::FloorToInt32(FMath::Clamp(Random01, 0.f, 1.f) * float(Choices)), Choices - 1) };
		if (bHasLast && Index >= Last) ++Index;
		return Index;
	}
}
