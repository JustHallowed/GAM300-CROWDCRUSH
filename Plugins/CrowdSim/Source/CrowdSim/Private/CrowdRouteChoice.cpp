#include "CrowdRouteChoice.h"
#include "CrowdLaneTuning.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneCostSnapshot.h"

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

	double DensitySpeedShare(double DensityPerM2, const FCrowdRouteChoiceTuning& Tuning) {
		if (DensityPerM2 <= 0.) return 1.;
		const double Jammed{ FMath::Clamp(DensityPerM2 / FMath::Max(double(Tuning.JamDensityPerM2), 0.01), 0., 1.) };
		return 1. - Jammed * (1. - double(Tuning.MinDensitySpeedShare));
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
		const double Length{ FMath::Max(double(Step.LengthCm), 0.) };
		// Open floor (no lane to fill): a crowd there slows an agent that walks; one carried by a belt isn't slowed (a lane's own
		// crowd is its load, below)
		const bool bOpenFloor{ Step.LaneStretchCm <= 0.f };
		const double Slowed{ bOpenFloor && !bStands ? DensitySpeedShare(double(Step.DensityPerM2), Tuning) : 1. };
		const double Net{ NetSpeed(Own * Slowed, double(Step.BeltCmPerSecond), Tuning) };

		FStepCost Cost;
		const double Time{ Length / Net };
		Cost.Time = float(Time);
		// The steps it takes itself per cm it gets along, relative to walking: a belt that carries it takes the rest
		Cost.Effort = float(ClimbEffortSeconds(Step.ClimbCm, Own > 0. ? Own * Slowed / Net : 0., Tuning));
		// How full the lane is (to what its whole length holds, no more: past it the wait counts), or on open floor how crowded it is
		// (to the density that is as uncomfortable as it gets), for as long as it's in it
		double Fill{};
		if (bOpenFloor) {
			Fill = FMath::Clamp(double(Step.DensityPerM2) / FMath::Max(double(Tuning.CrowdedDensityPerM2), 0.01), 0., 1.);
		} else {
			const double Load{ bStands ? double(Step.StandLoadPerLane) : double(Step.WalkLoadPerLane) };
			// A lane: LaneStretchCm > 0 here, so the division is defined (HeadwayCm has a ClampMin above 0)
			Fill = FMath::Clamp(Load / (double(Step.LaneStretchCm) / double(Tuning.HeadwayCm)), 0., 1.);
		}
		Cost.Crowd = float(Fill * Time * double(Tuning.CrowdDiscomfortShare));
		Cost.Total = float(Weighted(Cost, Preference));
		return Cost;
	}

	double EntryWaitSeconds(double LoadPerLane, double LaneStretchCm, double SpeedCmPerSecond, double GateWaitSeconds, const FCrowdRouteChoiceTuning& Tuning) {
		// Each agent heading into the lane before it is, to some share, ahead of it at the mouth, however empty the lane still is: the
		// wait starts with the first of them, not once the lane is full (else every agent takes the nearest until it is)
		const double Ahead{ SpeedCmPerSecond > 0. && LoadPerLane > 0. ? LoadPerLane * double(Tuning.QueueAheadShare) * double(Tuning.HeadwayCm) / SpeedCmPerSecond : 0. };
		return FMath::Max3(LaneWaitSeconds(LoadPerLane, LaneStretchCm, SpeedCmPerSecond, double(Tuning.HeadwayCm)), GateWaitSeconds, Ahead);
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

	double Visibility(double DistanceCm, const FCrowdRouteChoiceTuning& Tuning) {
		if (Tuning.VisionReachCm <= 0.f) return 1.;
		const double Past{ (DistanceCm - double(Tuning.VisionReachCm)) / FMath::Max(double(Tuning.VisionFadeCm), 1.) };
		return 1. - FMath::Clamp(Past, 0., 1.);
	}

	double NoiseFactor(int32 Seed, int32 Key, double Share) {
		if (Share <= 0.) return 1.;
		// Spread over -1..1
		return 1. + Share * (HashUnit(Seed, Key) * 2. - 1.);
	}

	double HashUnit(int32 Seed, int32 Key) {
		// The two mixed so that near numbers (an agent's seed and a zone's index are both small) end up far apart: a multiplicative
		// combine and a finalizer (murmur3's), whose bits all depend on all of the input
		uint32 Hash{ uint32(Seed) * 0x9E3779B1u + (uint32(Key) + 0x7F4A7C15u) * 0x85EBCA6Bu };
		Hash ^= Hash >> 16;
		Hash *= 0x85EBCA6Bu;
		Hash ^= Hash >> 13;
		Hash *= 0xC2B2AE35u;
		Hash ^= Hash >> 16;
		return double(Hash) / double(TNumericLimits<uint32>::Max());
	}

	// A key for this decision of its own, not the one NoiseFactor uses for the same zone (how it misjudges it)
	constexpr int32 AgainstFlowKeySalt{ 0x2F6E2B1 };

	FWayJudgement JudgeZoneWay(const FCrowdZoneCost& Zone, int32 Way, bool bOwn, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning, double Noise, double Seen) {
		const double Walk{ FMath::Max(double(Preference.WalkSpeedCmPerSecond), 1.) };
		const float Climb{ Zone.CentreLine.Num() >= 2 ? float(Zone.CentreLine.Last().Z - Zone.CentreLine[0].Z) : 0.f };
		const FCrowdZoneCost::FWay& W{ Zone.Ways[Way] };
		FWayJudgement Out;
		// An agent that already heads into the zone (its last route's claims, planning again) is not its own queue
		const double WalkLoad{ bOwn ? FMath::Max(W.WalkLoad - 1.f, 0.f) : W.WalkLoad };
		const double StandLoad{ bOwn ? FMath::Max(W.StandLoad - 1.f, 0.f) : W.StandLoad };
		const double GateWaitAll{ bOwn ? W.GateWaitIfOneFewer : W.GateWaitSeconds };
		// What it doesn't see it takes for empty: the queue (the lane loads and the gate's wait) is as much of it as it sees
		Out.WalkLoad = float(WalkLoad * Seen);
		Out.StandLoad = float(StandLoad * Seen);
		const double GateWait{ GateWaitAll * Seen };
		FStep Whole;
		Whole.LengthCm = Zone.LengthCm;
		Whole.ClimbCm = Way == 0 ? Climb : -Climb;
		Whole.BeltCmPerSecond = W.BeltCmPerSecond;
		Whole.WalkLoadPerLane = Out.WalkLoad;
		Whole.StandLoadPerLane = Out.StandLoad;
		Whole.LaneStretchCm = Zone.LengthCm;
		Out.bWalks = W.BeltCmPerSecond <= 0.f || WalksBelt(Whole, W.bHasWalkingLanes, GateWait, Preference, Tuning);
		double WaitSeconds{ PassCost(Whole, Out.bWalks, GateWait, Preference, Tuning).EntryWaitSeconds };
		// A way closed for now (an alternating zone that will turn) costs the time to turn
		if (!W.bOpen) {
			if (W.bClosedForNow) {
				WaitSeconds += double(Tuning.SwitchWaitSeconds);
			} else {
				// Against the flow: never where it is mandatory; elsewhere only an agent that happens to consider it (a small chance
				// by its Defiance, its own for this zone for good) can, and it costs it dearly
				WaitSeconds += double(Tuning.AgainstFlowSeconds);
				// None at Defiance 0, whatever the chance's range says: lane planning (FCrowdLanePreference) agrees an agent with none never goes
				// against a flow
				const double Chance{ Preference.Defiance > 0.f ? FMath::Clamp(CrowdTuning::ByTrait(Tuning.AgainstFlowChanceByDefiance, Preference.Defiance), 0., 1.) : 0. };
				const bool bConsiders{ Chance > 0. && HashUnit(Preference.Seed, Zone.ZoneId + AgainstFlowKeySalt) < Chance };
				Out.bForbidden = Zone.bFlowMandatory || !bConsiders;
			}
		}
		// A kind of zone the agent never goes through (its personality's BlockedZones) is no way for it, however long the way round (no wait
		// to weigh: it never goes)
		if (EnumHasAnyFlags(Zone.Kinds, Preference.BlockedZones)) Out.bForbidden = true;
		Out.WaitSeconds = WaitSeconds;
		Out.EntryCm = WaitSeconds * double(Preference.WaitWeight) * Walk * Noise;
		return Out;
	}

	int32 WayInto(const FCrowdZoneCost& Zone, const FVector& Location) {
		if (Zone.Ways[0].bOpen != Zone.Ways[1].bOpen) return Zone.Ways[0].bOpen ? 0 : 1;
		const bool bNearerEnd{ Zone.CentreLine.Num() >= 2 && FVector::DistSquared2D(Location, Zone.CentreLine.Last()) < FVector::DistSquared2D(Location, Zone.CentreLine[0]) };
		return bNearerEnd ? 1 : 0;
	}

	double ExpectedEntrySeconds(const FCrowdZoneCost& Zone, int32 Way, bool bOwn, const FCrowdRoutePreference& Preference, const FCrowdRouteChoiceTuning& Tuning, double Seen) {
		return JudgeZoneWay(Zone, Way, bOwn, Preference, Tuning, 1., Seen).WaitSeconds;
	}
}
