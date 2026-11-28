#include "CrowdLiftCabin.h"
#include "Algo/IsSorted.h"

CrowdLift::FCabinPose CrowdLift::FCabin::GetPose() const {
	FCabinPose Pose;
	Pose.Phase = Phase;
	Pose.Stop = int8(Stop);
	Pose.TargetStop = int8(TargetStop);
	Pose.Direction = int8(Direction);
	Pose.PhaseSeconds = PhaseSeconds;
	Pose.HeightCm = HeightCm;
	for (int32 Index{}; Index < 32; ++Index) {
		if (Calls.IsValidIndex(Index) && Calls[Index]) Pose.Calls |= 1u << Index;
		if (Requests.IsValidIndex(Index) && Requests[Index]) Pose.Requests |= 1u << Index;
	}
	return Pose;
}

void CrowdLift::FCabin::SetPose(const FCabinPose& Pose) {
	const int32 Stops{ StopHeightsCm.Num() };
	if (Stops <= 0) return;
	Phase = Pose.Phase;
	Stop = FMath::Clamp(int32(Pose.Stop), 0, Stops - 1);
	TargetStop = FMath::Clamp(int32(Pose.TargetStop), 0, Stops - 1);
	Direction = FMath::Clamp(int32(Pose.Direction), -1, 1);
	PhaseSeconds = FMath::Max(Pose.PhaseSeconds, 0.f);
	// Within the floors it serves (a damaged recording can't put it anywhere else)
	HeightCm = FMath::Clamp(FMath::IsFinite(Pose.HeightCm) ? Pose.HeightCm : StopHeightsCm[Stop], StopHeightsCm[0], StopHeightsCm.Last());
	for (int32 Index{}; Index < Calls.Num() && Index < 32; ++Index) Calls[Index] = (Pose.Calls >> Index) & 1u;
	for (int32 Index{}; Index < Requests.Num() && Index < 32; ++Index) Requests[Index] = (Pose.Requests >> Index) & 1u;
}

void CrowdLift::FCabin::Setup(TConstArrayView<float> InStopHeightsCm, float InSpeedCmPerSecond) {
	StopHeightsCm = InStopHeightsCm;
	ensureMsgf(Algo::IsSorted(StopHeightsCm), TEXT("A lift's stop heights must be ascending: its lobbies are indexed like them"));
	SpeedCmPerSecond = FMath::Max(InSpeedCmPerSecond, 1.f);
	Calls.Init(false, StopHeightsCm.Num());
	Requests.Init(false, StopHeightsCm.Num());
	Phase = EPhase::Idle;
	Stop = TargetStop = 0;
	PhaseSeconds = 0.f;
	HeightCm = StopHeightsCm.IsEmpty() ? 0.f : StopHeightsCm[0];
	Direction = 0;
}

bool CrowdLift::FCabin::Call(int32 AtStop) {
	if (!Calls.IsValidIndex(AtStop)) return false;
	Calls[AtStop] = true;
	return true;
}

bool CrowdLift::FCabin::Request(int32 AtStop) {
	if (!Requests.IsValidIndex(AtStop)) return false;
	Requests[AtStop] = true;
	return true;
}

bool CrowdLift::FCabin::HasPending() const {
	for (int32 i{}; i < Calls.Num(); ++i) if (IsPending(i)) return true;
	return false;
}

void CrowdLift::FCabin::ClearPending(int32 AtStop) {
	if (Calls.IsValidIndex(AtStop)) Calls[AtStop] = false;
	if (Requests.IsValidIndex(AtStop)) Requests[AtStop] = false;
}

void CrowdLift::FCabin::OpenDoors(int32 AtStop) {
	Stop = TargetStop = AtStop;
	ClearPending(AtStop);
	Phase = EPhase::DoorsOpening;
	PhaseSeconds = 0.f;
}

int32 CrowdLift::FCabin::ChooseNext() const {
	// The nearest pending stop ahead in the way it was going, else the nearest the other way (it turns round), else, never moved, the nearest
	int32 Ahead{ INDEX_NONE }, Behind{ INDEX_NONE };
	for (int32 i{}; i < StopHeightsCm.Num(); ++i) {
		if (i == Stop || !IsPending(i)) continue;
		const bool bUp{ i > Stop };
		const bool bAhead{ Direction == 0 || (bUp == (Direction > 0)) };
		int32& Best{ bAhead ? Ahead : Behind };
		if (Best == INDEX_NONE || FMath::Abs(i - Stop) < FMath::Abs(Best - Stop)) Best = i;
	}
	return Ahead != INDEX_NONE ? Ahead : Behind;
}

double CrowdLift::FCabin::DwellLimit(const FCrowdLiftTuning& Tuning, bool bHoldDoors) {
	return bHoldDoors ? FMath::Max(Tuning.MaxDwellSeconds, Tuning.MinDwellSeconds) : Tuning.MinDwellSeconds;
}

double CrowdLift::FCabin::PhaseDuration(const FCrowdLiftTuning& Tuning) const {
	switch (Phase) {
	case EPhase::DoorsOpening: return Tuning.DoorOpenSeconds;
	case EPhase::DoorsClosing: return Tuning.DoorCloseSeconds;
	case EPhase::DoorsOpen: return Tuning.MinDwellSeconds;
	case EPhase::Travelling:
		return StopHeightsCm.IsValidIndex(Stop) && StopHeightsCm.IsValidIndex(TargetStop)
			? TravelSeconds(StopHeightsCm[Stop], StopHeightsCm[TargetStop], SpeedCmPerSecond, Tuning) : 0.;
	default: return 0.;
	}
}

bool CrowdLift::FCabin::Tick(float DeltaSeconds, const FCrowdLiftTuning& Tuning, bool bHoldDoors, bool bPeopleInDoorway) {
	if (StopHeightsCm.IsEmpty() || !bInService) return false;
	bool bJustOpened{ false };
	float Left{ DeltaSeconds };
	// A step can pass through several phases (a long frame, a short phase): each takes what it needs and passes the rest on
	for (int32 Guard{}; Guard < 8; ++Guard) {
		switch (Phase) {
		case EPhase::Idle: {
			if (IsPending(Stop)) {
				OpenDoors(Stop);
				break;
			}
			const int32 Next{ ChooseNext() };
			if (Next == INDEX_NONE) return bJustOpened;
			TargetStop = Next;
			Direction = Next > Stop ? 1 : -1;
			Phase = EPhase::Travelling;
			PhaseSeconds = 0.f;
			break;
		}
		case EPhase::Travelling: {
			const double Duration{ PhaseDuration(Tuning) };
			const double Remaining{ Duration - PhaseSeconds };
			if (double(Left) < Remaining) {
				PhaseSeconds += Left;
				// Easing in and out over the trip, so it doesn't jerk off and arrive; the trip's time is as the estimates take it
				const double T{ Duration > UE_SMALL_NUMBER ? PhaseSeconds / Duration : 1. };
				const double Ease{ T * T * (3. - 2. * T) };
				HeightCm = float(FMath::Lerp(double(StopHeightsCm[Stop]), double(StopHeightsCm[TargetStop]), Ease));
				return bJustOpened;
			}
			Left -= float(FMath::Max(Remaining, 0.));
			HeightCm = StopHeightsCm[TargetStop];
			OpenDoors(TargetStop);
			break;
		}
		case EPhase::DoorsOpening: {
			const float Remaining{ float(PhaseDuration(Tuning)) - PhaseSeconds };
			if (Left < Remaining) {
				PhaseSeconds += Left;
				return bJustOpened;
			}
			Left -= FMath::Max(Remaining, 0.f);
			Phase = EPhase::DoorsOpen;
			PhaseSeconds = 0.f;
			bJustOpened = true;
			break;
		}
		case EPhase::DoorsOpen: {
			// Somebody calling it from the stop it stands at, doors open, is let on at once: its call is answered
			if (IsPending(Stop)) ClearPending(Stop);
			// Still boarding or getting out: the doors stay open, to the longest it waits; released, they shut once the minimum dwell is over
			float Remaining{ float(DwellLimit(Tuning, bHoldDoors)) - PhaseSeconds };
			// Someone is walking in or out: the doors stay for them past the usual limit, up to a hard one (they would be shut out and put back otherwise)
			if (bPeopleInDoorway && PhaseSeconds < Tuning.MaxDwellSeconds + Tuning.DoorwayGraceSeconds) Remaining = FMath::Max(Remaining, Left + 0.001f);
			if (Left < Remaining) {
				PhaseSeconds += Left;
				return bJustOpened;
			}
			Left -= FMath::Max(Remaining, 0.f);
			Phase = EPhase::DoorsClosing;
			PhaseSeconds = 0.f;
			break;
		}
		case EPhase::DoorsClosing: {
			const float Remaining{ float(PhaseDuration(Tuning)) - PhaseSeconds };
			if (Left < Remaining) {
				PhaseSeconds += Left;
				return bJustOpened;
			}
			Left -= FMath::Max(Remaining, 0.f);
			Phase = EPhase::Idle;
			PhaseSeconds = 0.f;
			break;
		}
		}
	}
	return bJustOpened;
}

void CrowdLift::FCabin::FillView(FView& OutView, const FCrowdLiftTuning& Tuning) const {
	OutView.StopHeightsCm = StopHeightsCm;
	OutView.SpeedCmPerSecond = SpeedCmPerSecond;
	OutView.bInService = bInService;
	OutView.Phase = Phase;
	// While travelling, the stop it is heading for
	OutView.CabinStop = Phase == EPhase::Travelling ? TargetStop : Stop;
	OutView.PhaseSecondsLeft = float(FMath::Max(PhaseDuration(Tuning) - double(PhaseSeconds), 0.));
}
