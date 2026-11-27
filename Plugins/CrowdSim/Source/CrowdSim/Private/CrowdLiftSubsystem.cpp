#include "CrowdLiftSubsystem.h"
#include "CrowdLaneSettings.h"

TStatId UCrowdLiftSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdLiftSubsystem, STATGROUP_Tickables);
}

void UCrowdLiftSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
	if (Lifts.IsEmpty()) return;
	const FCrowdLiftTuning& Tuning{ UCrowdLaneSettings::Get().Lift };
	for (TPair<int32, FLift>& Pair : Lifts) Pair.Value.Cabin.Tick(DeltaTime, Tuning);
}

void UCrowdLiftSubsystem::GetLiftIds(TArray<int32>& Out) const {
	for (const TPair<int32, FLift>& Pair : Lifts) Out.Add(Pair.Key);
}

bool UCrowdLiftSubsystem::FindLeg(const FVector& A, const FVector& B, CrowdLift::FLeg& OutLeg) const {
	double BestFit{ -1. };
	for (const TPair<int32, FLift>& Pair : Lifts) {
		const TArray<FVector>& Lobbies{ Pair.Value.Setup.Lobbies };
		for (int32 Low{}; Low < Lobbies.Num(); ++Low) {
			for (int32 High{ Low + 1 }; High < Lobbies.Num(); ++High) {
				bool bAIsLow;
				const double Fit{ CrowdLift::MatchLink(A, B, Lobbies[Low], Lobbies[High], bAIsLow) };
				if (Fit < 0. || (BestFit >= 0. && Fit >= BestFit)) continue;
				BestFit = Fit;
				OutLeg.LiftId = Pair.Key;
				OutLeg.FromStop = bAIsLow ? Low : High;
				OutLeg.ToStop = bAIsLow ? High : Low;
				OutLeg.Lobby = A;
				OutLeg.Exit = B;
			}
		}
	}
	return BestFit >= 0.;
}

int32 UCrowdLiftSubsystem::AddLift(const FCrowdLiftSetup& Setup) {
	const int32 Id{ NextId++ };
	FLift& Lift{ Lifts.Add(Id) };
	Lift.Setup = Setup;
	Lift.Cabin.Setup(Setup.StopHeightsCm, Setup.SpeedCmPerSecond);
	Lift.Cabin.bInService = Setup.bInService;
	return Id;
}

bool UCrowdLiftSubsystem::UpdateLift(int32 LiftId, const FCrowdLiftSetup& Setup) {
	FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift) return false;
	// The cabin starts again only if it has other floors or another speed; moving a lift or changing who it holds leaves it where it is
	const bool bSameRun{ Lift->Setup.StopHeightsCm == Setup.StopHeightsCm && Lift->Setup.SpeedCmPerSecond == Setup.SpeedCmPerSecond };
	Lift->Setup = Setup;
	if (!bSameRun) Lift->Cabin.Setup(Setup.StopHeightsCm, Setup.SpeedCmPerSecond);
	Lift->Cabin.bInService = Setup.bInService;
	return true;
}

void UCrowdLiftSubsystem::RemoveLift(int32 LiftId) {
	Lifts.Remove(LiftId);
}

const FCrowdLiftSetup* UCrowdLiftSubsystem::GetSetup(int32 LiftId) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	return Lift ? &Lift->Setup : nullptr;
}

const CrowdLift::FCabin* UCrowdLiftSubsystem::GetCabin(int32 LiftId) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	return Lift ? &Lift->Cabin : nullptr;
}

bool UCrowdLiftSubsystem::Call(int32 LiftId, int32 Stop) {
	FLift* Lift{ Lifts.Find(LiftId) };
	return Lift && Lift->Cabin.Call(Stop);
}

bool UCrowdLiftSubsystem::Request(int32 LiftId, int32 Stop) {
	FLift* Lift{ Lifts.Find(LiftId) };
	return Lift && Lift->Cabin.Request(Stop);
}

bool UCrowdLiftSubsystem::GetView(int32 LiftId, CrowdLift::FView& OutView) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift) return false;
	Lift->Cabin.FillView(OutView, UCrowdLaneSettings::Get().Lift);
	OutView.Capacity = Lift->Setup.Capacity;
	return true;
}
