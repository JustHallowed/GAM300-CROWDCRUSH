#include "CrowdLiftSubsystem.h"
#include "CrowdLaneSettings.h"
#include "MassEntitySubsystem.h"

TStatId UCrowdLiftSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdLiftSubsystem, STATGROUP_Tickables);
}

void UCrowdLiftSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
	if (Lifts.IsEmpty()) return;
	const UCrowdLaneSettings& Settings{ UCrowdLaneSettings::Get() };
	const double Now{ GetWorld()->GetTimeSeconds() };
	// Riders whose agent is gone (despawned aboard) give their place back
	if (!Riders.IsEmpty()) {
		if (const UMassEntitySubsystem* Mass{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() }) {
			const FMassEntityManager& Entities{ Mass->GetEntityManager() };
			for (auto It{ Riders.CreateIterator() }; It; ++It) {
				if (!Entities.IsEntityValid(It.Key())) It.RemoveCurrent();
			}
		}
	}
	for (TPair<int32, FLift>& Pair : Lifts) {
		FLift& Lift{ Pair.Value };
		const CrowdLift::FCabin& Cabin{ Lift.Cabin };
		bool bHoldDoors{ false };
		// Those aboard and walking in take room; the doors are held while any walks in (at the open stop) or out
		int32 Aboard{ 0 };
		for (const TPair<FMassEntityHandle, FRiderRecord>& Record : Riders) {
			if (Record.Value.LiftId != Pair.Key) continue;
			const CrowdLift::FRider& Rider{ Record.Value.Rider };
			Aboard += CrowdLift::TakesRoom(Rider) ? 1 : 0;
			bHoldDoors |= Cabin.AreDoorsOpen() && CrowdLift::HoldsDoors(Rider, Cabin.Stop);
		}
		for (int32 Stop{}; Stop < Lift.Queues.Num(); ++Stop) {
			FCrowdLiftStopQueue& Queue{ Lift.Queues[Stop] };
			// The doors are open here: the queue lets agents in while the cabin has room (those aboard or walking in take it)
			const bool bOpenHere{ Cabin.bInService && Cabin.AreDoorsOpen() && Cabin.Stop == Stop };
			Queue.Update(bOpenHere, Lift.Setup.Capacity - Aboard, Now, Settings.Gates);
			bHoldDoors |= bOpenHere && Queue.HasBoarding();
			// Someone waits and its doors aren't open here: it is called (again, once it has gone off with a full cabin)
			if (Queue.NumQueued() > 0 && !bOpenHere && !Cabin.IsClosingAt(Stop)) Lift.Cabin.Call(Stop);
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
		// Its queues were for other stops, and its riders were bound for them
		Lift->Queues.Reset();
		Lift->Queues.SetNum(Setup.StopHeightsCm.Num());
		ReleaseRidersOf(LiftId);
	}
	Lift->Cabin.bInService = Setup.bInService;
	return true;
}

void UCrowdLiftSubsystem::ReleaseRidersOf(int32 LiftId) {
	// Let go where they stand (the processor untags them)
	for (auto It{ Riders.CreateIterator() }; It; ++It) {
		if (It.Value().LiftId != LiftId) continue;
		PendingReleases.Add(It.Key());
		It.RemoveCurrent();
	}
}

void UCrowdLiftSubsystem::RemoveLift(int32 LiftId) {
	ReleaseRidersOf(LiftId);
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
	if (!Lift->Cabin.IsClosingAt(Stop)) Lift->Cabin.Call(Stop);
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

int32 UCrowdLiftSubsystem::GetNumAboard(int32 LiftId) const {
	int32 Count{ 0 };
	for (const TPair<FMassEntityHandle, FRiderRecord>& Record : Riders) {
		if (Record.Value.LiftId == LiftId && CrowdLift::TakesRoom(Record.Value.Rider)) ++Count;
	}
	return Count;
}

bool UCrowdLiftSubsystem::Board(FMassEntityHandle Agent, int32 LiftId, int32 FromStop, int32 ToStop, float WalkSpeed) {
	FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift || !Lift->Queues.IsValidIndex(FromStop) || !Lift->Setup.StopHeightsCm.IsValidIndex(ToStop) || FromStop == ToStop) return false;
	if (Riders.Contains(Agent) || !Lift->Queues[FromStop].IsAdmitted(Agent)) return false;
	if (GetNumAboard(LiftId) >= Lift->Setup.Capacity) return false;
	// The lowest place nobody aboard or walking in has
	TSet<int32> Taken;
	for (const TPair<FMassEntityHandle, FRiderRecord>& Record : Riders) {
		if (Record.Value.LiftId == LiftId && CrowdLift::TakesRoom(Record.Value.Rider)) Taken.Add(Record.Value.Rider.Slot);
	}
	int32 Slot{ 0 };
	while (Taken.Contains(Slot)) ++Slot;
	Lift->Queues[FromStop].Leave(Agent);
	FRiderRecord& Record{ Riders.Add(Agent) };
	Record.LiftId = LiftId;
	Record.Rider = { Agent, FromStop, ToStop, Slot, CrowdLift::ERiderPhase::Boarding, WalkSpeed };
	// It wants to get out at ToStop
	Lift->Cabin.Request(ToStop);
	// Tagged next frame, and no longer to be untagged (it was let go of another lift, or this one, a moment ago)
	PendingReleases.Remove(Agent);
	PendingRiders.AddUnique(Agent);
	return true;
}

bool UCrowdLiftSubsystem::MakeRiderContext(int32 LiftId, const CrowdLift::FRider& Rider, CrowdLift::FRiderContext& OutContext) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift || !Lift->Setup.Lobbies.IsValidIndex(Rider.FromStop) || !Lift->Setup.Lobbies.IsValidIndex(Rider.ToStop)) return false;
	const FCrowdLiftSetup& Setup{ Lift->Setup };
	const FCrowdLiftTuning& Tuning{ UCrowdLaneSettings::Get().Lift };
	// The cabin's frame: x towards the door (opposite the way in), y to the left of the way in
	const FVector Inward{ Setup.Inward.GetSafeNormal2D() };
	const FVector Door{ -Inward };
	const FVector Left{ Inward.Y, -Inward.X, 0. };
	const FVector2D Offset{ CrowdLift::SlotOffset(Rider.Slot, Setup.Capacity, Setup.CabinSizeCm, Tuning.CabinMarginCm) };
	OutContext.CabinHeightCm = Lift->Cabin.HeightCm;
	OutContext.Slot = FVector(Setup.CabinCentre.X, Setup.CabinCentre.Y, Lift->Cabin.HeightCm) + Door * Offset.X + Left * Offset.Y;
	OutContext.Exit = Setup.Lobbies[Rider.ToStop];
	OutContext.Entry = Setup.Lobbies[Rider.FromStop];
	OutContext.bDoorsOpenAtFrom = Lift->Cabin.bInService && Lift->Cabin.AreDoorsOpen() && Lift->Cabin.Stop == Rider.FromStop;
	OutContext.bDoorsOpenAtTo = Lift->Cabin.AreDoorsOpen() && Lift->Cabin.Stop == Rider.ToStop;
	return true;
}

bool UCrowdLiftSubsystem::StepRider(FMassEntityHandle Agent, float DeltaSeconds, const FVector& Location, FVector& OutLocation, bool& bOutRelease) {
	bOutRelease = false;
	FRiderRecord* Record{ Riders.Find(Agent) };
	CrowdLift::FRiderContext Context;
	if (!Record) return false;
	if (!MakeRiderContext(Record->LiftId, Record->Rider, Context)) {
		// Its lift lost the stops it rode between (it was edited): let go where it stands
		Riders.Remove(Agent);
		return false;
	}
	const CrowdLift::FRiderStep Step{ CrowdLift::StepRider(Record->Rider, Location, Context, DeltaSeconds, UCrowdLaneSettings::Get().Lift.RiderReachCm) };
	OutLocation = Step.Location;
	bOutRelease = Step.bRelease;
	if (Step.bRelease) Riders.Remove(Agent);
	return true;
}

void UCrowdLiftSubsystem::TakePendingRiders(TArray<FMassEntityHandle>& Out) {
	Out.Append(PendingRiders);
	PendingRiders.Reset();
}

void UCrowdLiftSubsystem::TakePendingReleases(TArray<FMassEntityHandle>& Out) {
	Out.Append(PendingReleases);
	PendingReleases.Reset();
}

bool UCrowdLiftSubsystem::GetView(int32 LiftId, CrowdLift::FView& OutView) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift) return false;
	Lift->Cabin.FillView(OutView, UCrowdLaneSettings::Get().Lift);
	OutView.Capacity = Lift->Setup.Capacity;
	OutView.Riders = GetNumAboard(LiftId);
	OutView.Waiting.SetNum(Lift->Queues.Num());
	OutView.DisabledWaiting.SetNum(Lift->Queues.Num());
	for (int32 Stop{}; Stop < Lift->Queues.Num(); ++Stop) {
		OutView.Waiting[Stop] = Lift->Queues[Stop].NumQueued();
		OutView.DisabledWaiting[Stop] = Lift->Queues[Stop].CountQueuedWithPriority(CrowdLift::DisabledPriority);
	}
	return true;
}
