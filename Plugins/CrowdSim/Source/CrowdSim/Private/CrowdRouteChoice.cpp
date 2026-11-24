#include "CrowdRouteChoice.h"
#include "CrowdLaneTuning.h"
#include "CrowdRoutePreference.h"

namespace CrowdRouteChoice {
	namespace {
		double Weighted(const FStepCost& Cost, const FCrowdRoutePreference& Preference) {
			return double(Cost.Time) * Preference.TimeWeight + double(Cost.Effort) * Preference.EffortWeight + double(Cost.Crowd) * Preference.CrowdWeight;
		}
	}

	double NetSpeed(double OwnSpeed, double BeltCmPerSecond, const FCrowdRouteChoiceTuning& Tuning) {
		// Against a belt it still makes some way, never less than a share of its pace
		double Net{ OwnSpeed + BeltCmPerSecond };
		if (OwnSpeed > 0.) Net = FMath::Max(Net, OwnSpeed * double(Tuning.MinNetSpeedShare));
		return FMath::Max(Net, 1.);
	}

	double LaneWaitSeconds(double LoadPerLane, double StretchCm, double SpeedCmPerSecond, double HeadwayCm) {
		if (LoadPerLane <= 0. || SpeedCmPerSecond <= 0. || HeadwayCm <= 0.) return 0.;
		const double Excess{ LoadPerLane - StretchCm / HeadwayCm };
		return Excess > 0. ? Excess * HeadwayCm / SpeedCmPerSecond : 0.;
	}

	double ClimbEffortSeconds(double ClimbCm, double OwnSteps, const FCrowdRouteChoiceTuning& Tuning) {
		const double Metres{ ClimbCm * 0.01 };
		const double Gained{ Metres > 0. ? Metres : -Metres * double(Tuning.DescentEffortShare) };
		return Gained * double(Tuning.ClimbEffortSecondsPerMetre) * OwnSteps;
	}

	FStepCost StepCost(const FStep& Step, bool bWalking, const FCrowdRoutePreference& Preference, const FCrowdRouteChoiceTuning& Tuning) {
		const double Walk{ FMath::Max(double(Preference.WalkSpeedCmPerSecond), 1.) };
		// Standing is only on a belt that carries it along
		const bool bStands{ !bWalking && Step.BeltCmPerSecond > 0.f };
		const double Own{ bStands ? 0. : Walk };
		const double Net{ NetSpeed(Own, double(Step.BeltCmPerSecond), Tuning) };
		const double Length{ FMath::Max(double(Step.LengthCm), 0.) };

		FStepCost Cost;
		const double Time{ Length / Net };
		Cost.Time = float(Time);
		// The steps it takes itself per cm it gets along, relative to walking: a belt that carries it takes the rest
		Cost.Effort = float(ClimbEffortSeconds(Step.ClimbCm, Own > 0. ? Own / Net : 0., Tuning));
		// How full the lane is (to what its whole length holds, no more: past it the wait counts), for as long as it's in it
		const double Load{ bStands ? double(Step.StandLoadPerLane) : double(Step.WalkLoadPerLane) };
		const double Holds{ double(Step.LaneStretchCm) / double(Tuning.HeadwayCm) };
		Cost.Crowd = Holds > 0. ? float(FMath::Clamp(Load / Holds, 0., 1.) * Time * double(Tuning.CrowdDiscomfortShare)) : 0.f;
		Cost.Total = float(Weighted(Cost, Preference));
		return Cost;
	}

	double EntryWaitSeconds(double LoadPerLane, double LaneStretchCm, double SpeedCmPerSecond, double GateWaitSeconds, const FCrowdRouteChoiceTuning& Tuning) {
		return FMath::Max(LaneWaitSeconds(LoadPerLane, LaneStretchCm, SpeedCmPerSecond, double(Tuning.HeadwayCm)), GateWaitSeconds);
	}

	double FPassCost::Total(const FCrowdRoutePreference& Preference) const {
		return StepsWeighted + EntryWaitSeconds * double(Preference.WaitWeight);
	}

	FPassCost PassCost(const FStep& Whole, bool bWalking, double GateWaitSeconds, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning) {
		const double Walk{ FMath::Max(double(Preference.WalkSpeedCmPerSecond), 1.) };
		// Standing is only on a belt that carries it along
		const bool bStands{ !bWalking && Whole.BeltCmPerSecond > 0.f };
		FPassCost Pass;
		Pass.NetCmPerSecond = NetSpeed(bStands ? 0. : Walk, double(Whole.BeltCmPerSecond), Tuning);
		Pass.StepsWeighted = double(StepCost(Whole, bWalking, Preference, Tuning).Total);
		const double Load{ bStands ? double(Whole.StandLoadPerLane) : double(Whole.WalkLoadPerLane) };
		Pass.EntryWaitSeconds = EntryWaitSeconds(Load, Whole.LaneStretchCm, Pass.NetCmPerSecond, GateWaitSeconds, Tuning);
		return Pass;
	}

	bool WalksBelt(const FStep& WholePass, bool bHasWalkingLanes, double GateWaitSeconds, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning) {
		if (WholePass.BeltCmPerSecond <= 0.f || !Preference.bMayWalkOnBelts || !bHasWalkingLanes) return false;
		// Walking when they cost the same
		return PassCost(WholePass, true, GateWaitSeconds, Preference, Tuning).Total(Preference)
			<= PassCost(WholePass, false, GateWaitSeconds, Preference, Tuning).Total(Preference);
	}

	double NoiseFactor(int32 Seed, int32 Key, double Share) {
		if (Share <= 0.) return 1.;
		// The two mixed so that near numbers (an agent's seed and a zone's index are both small) end up far apart: a multiplicative
		// combine and a finalizer (murmur3's), whose bits all depend on all of the input
		uint32 Hash{ uint32(Seed) * 0x9E3779B1u + (uint32(Key) + 0x7F4A7C15u) * 0x85EBCA6Bu };
		Hash ^= Hash >> 16;
		Hash *= 0x85EBCA6Bu;
		Hash ^= Hash >> 13;
		Hash *= 0xC2B2AE35u;
		Hash ^= Hash >> 16;
		// Spread over -1..1
		const double Unit{ double(Hash) / double(TNumericLimits<uint32>::Max()) * 2. - 1. };
		return 1. + Share * Unit;
	}
}
