#include "CrowdLiftSubsystem.h"
#include "CrowdLaneSettings.h"

TStatId UCrowdLiftSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdLiftSubsystem, STATGROUP_Tickables);
}

void UCrowdLiftSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
	if (Lifts.IsEmpty()) return;
	const UCrowdLaneSettings& Settings{ UCrowdLaneSettings::Get() };
	const double Now{ GetWorld()->GetTimeSeconds() };
	for (TPair<int32, FLift>& Pair : Lifts) {
		FLift& Lift{ Pair.Value };
		const CrowdLift::FCabin& Cabin{ Lift.Cabin };
		bool bHoldDoors{ false };
		for (int32 Stop{}; Stop < Lift.Queues.Num(); ++Stop) {
			FCrowdLiftStopQueue& Queue{ Lift.Queues[Stop] };
			// The doors are open here: the queue lets agents in while the cabin has room (riders don't exist yet, so it is all of it: the room must
			// count the riders once they do)
			const bool bOpenHere{ Cabin.bInService && Cabin.AreDoorsOpen() && Cabin.Stop == Stop };
			Queue.Update(bOpenHere, Lift.Setup.Capacity, Now, Settings.Gates);
			bHoldDoors |= bOpenHere && Queue.HasBoarding();
			// Someone waits and its doors aren't open here: it is called (again, once the doors have shut on a full cabin)
			if (Queue.NumQueued() > 0 && !bOpenHere) Lift.Cabin.Call(Stop);
		}
		Lift.Cabin.Tick(DeltaTime, Settings.Lift, bHoldDoors);
	}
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
	Lift.Queues.SetNum(Setup.StopHeightsCm.Num());
	return Id;
}

bool UCrowdLiftSubsystem::UpdateLift(int32 LiftId, const FCrowdLiftSetup& Setup) {
	FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift) return false;
	// The cabin starts again only if it has other floors or another speed; moving a lift or changing who it holds leaves it where it is
	const bool bSameRun{ Lift->Setup.StopHeightsCm == Setup.StopHeightsCm && Lift->Setup.SpeedCmPerSecond == Setup.SpeedCmPerSecond };
	Lift->Setup = Setup;
	if (!bSameRun) {
		Lift->Cabin.Setup(Setup.StopHeightsCm, Setup.SpeedCmPerSecond);
		// Its queues were for other stops
		Lift->Queues.Reset();
		Lift->Queues.SetNum(Setup.StopHeightsCm.Num());
	}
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

bool UCrowdLiftSubsystem::AskToBoard(int32 LiftId, int32 Stop, FMassEntityHandle Agent, const FCrowdQueueAsk& Ask, FCrowdQueueSpot& OutSpot) {
	OutSpot = FCrowdQueueSpot();
	FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift || !Lift->Queues.IsValidIndex(Stop) || !Lift->Cabin.bInService) return false;
	if (Lift->Queues[Stop].Ask(Agent, GetWorld()->GetTimeSeconds(), Ask, UCrowdLaneSettings::Get().Gates, OutSpot)) return true;
	// Queued: the cabin comes (the tick keeps calling it while anyone waits)
	Lift->Cabin.Call(Stop);
	return false;
}

void UCrowdLiftSubsystem::LeaveQueue(int32 LiftId, int32 Stop, FMassEntityHandle Agent) {
	FLift* Lift{ Lifts.Find(LiftId) };
	if (Lift && Lift->Queues.IsValidIndex(Stop)) Lift->Queues[Stop].Leave(Agent);
}

bool UCrowdLiftSubsystem::IsAdmitted(int32 LiftId, int32 Stop, FMassEntityHandle Agent) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	return Lift && Lift->Queues.IsValidIndex(Stop) && Lift->Queues[Stop].IsAdmitted(Agent);
}

bool UCrowdLiftSubsystem::GetQueuePlace(int32 LiftId, int32 Stop, FMassEntityHandle Agent, FVector& OutPlace, FVector& OutInward) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	FCrowdQueueSpot Spot;
	if (!Lift || !Lift->Queues.IsValidIndex(Stop) || !Lift->Setup.Lobbies.IsValidIndex(Stop) || !Lift->Queues[Stop].GetPlace(Agent, Spot)) return false;
	// Along is measured from the lobby point, back from it when negative; Beside is to the left of the way in (as the gantries')
	OutInward = Lift->Setup.Inward.GetSafeNormal2D();
	const FVector Left{ OutInward.Y, -OutInward.X, 0. };
	OutPlace = Lift->Setup.Lobbies[Stop] + OutInward * Spot.Along + Left * Spot.Beside;
	return true;
}

void UCrowdLiftSubsystem::TakeAgentsToWake(TArray<FMassEntityHandle>& Out) {
	for (TPair<int32, FLift>& Pair : Lifts) {
		for (FCrowdLiftStopQueue& Queue : Pair.Value.Queues) Queue.TakeAgentsToWake(Out);
	}
}

bool UCrowdLiftSubsystem::GetView(int32 LiftId, CrowdLift::FView& OutView) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift) return false;
	Lift->Cabin.FillView(OutView, UCrowdLaneSettings::Get().Lift);
	OutView.Capacity = Lift->Setup.Capacity;
	OutView.Waiting.SetNum(Lift->Queues.Num());
	OutView.DisabledWaiting.SetNum(Lift->Queues.Num());
	for (int32 Stop{}; Stop < Lift->Queues.Num(); ++Stop) {
		OutView.Waiting[Stop] = Lift->Queues[Stop].NumQueued();
		OutView.DisabledWaiting[Stop] = Lift->Queues[Stop].CountQueuedWithPriority(CrowdLift::DisabledPriority);
	}
	return true;
}
