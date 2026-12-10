#include "CrowdLiftSubsystem.h"
#include "CrowdLaneSettings.h"
#include "MassEntitySubsystem.h"
#include "NavigationSystem.h"
#include "WaypointHandlerSubsystem.h"
#include "MassSignalSubsystem.h"
#include "MassStateTreeTypes.h"

void UCrowdLiftSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);
	// Its queues are asked for by agent through the directory (the Queue state)
	if (UCrowdQueueDirectory* Directory{ Collection.InitializeDependency<UCrowdQueueDirectory>() }) Directory->Register(this);
}

void UCrowdLiftSubsystem::Deinitialize() {
	if (UCrowdQueueDirectory* Directory{ GetWorld() ? GetWorld()->GetSubsystem<UCrowdQueueDirectory>() : nullptr }) Directory->Unregister(this);
	Super::Deinitialize();
}

float UCrowdLiftSubsystem::GetKeepClearDistance(const FVector& Point) const {
	float Nearest{ TNumericLimits<float>::Max() };
	const float FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
	for (const TPair<int32, FLift>& Pair : Lifts) {
		const FCrowdLiftSetup& Setup{ Pair.Value.Setup };
		for (const FVector& Lobby : Setup.Lobbies) {
			// Its own floor only; the lobby's reach is its doorway's half width (how far round it the waiting is kept clear is the caller's margin: FCrowdDwellTuning::KeepClearCm, which the lift's waiting places can outreach)
			if (FMath::Abs(Point.Z - Lobby.Z) > FloorTolerance) continue;
			Nearest = FMath::Min(Nearest, float(FVector::Dist2D(Point, Lobby) - 0.5 * double(Setup.CabinSizeCm.Y)));
		}
	}
	return Nearest;
}

TStatId UCrowdLiftSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdLiftSubsystem, STATGROUP_Tickables);
}

void UCrowdLiftSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
	// Agents let go of a lift, and those whose place in a queue moved or who were let in: their StateTrees look again
	TArray<FMassEntityHandle> Wake{ MoveTemp(ToWake) };
	ToWake.Reset();
	TakeAgentsToWake(Wake);
	if (!Wake.IsEmpty()) {
		if (UMassSignalSubsystem* Signals{ GetWorld()->GetSubsystem<UMassSignalSubsystem>() }) Signals->SignalEntities(UE::Mass::Signals::StateTreeActivate, Wake);
	}
	if (Lifts.IsEmpty()) return;
	const UCrowdLaneSettings& Settings{ UCrowdLaneSettings::Get() };
	const double Now{ GetWorld()->GetTimeSeconds() };
	// Agents that called the cabin and never came (and any that are gone) are forgotten, so the doors stop waiting for them
	for (auto It{ Approaching.CreateIterator() }; It; ++It) {
		if (Now - It.Value().Since > double(Settings.Lift.ApproachHoldSeconds)) It.RemoveCurrent();
	}
	// Riders and rides whose agent is gone (despawned aboard or in the queue) give their place back
	if (!Riders.IsEmpty() || !Rides.IsEmpty() || !Approaching.IsEmpty()) {
		if (const UMassEntitySubsystem* Mass{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() }) {
			const FMassEntityManager& Entities{ Mass->GetEntityManager() };
			for (auto It{ Riders.CreateIterator() }; It; ++It) {
				if (!Entities.IsEntityValid(It.Key())) It.RemoveCurrent();
			}
			for (auto It{ Rides.CreateIterator() }; It; ++It) {
				if (Entities.IsEntityValid(It.Key())) continue;
				LeaveQueue(It.Value().LiftId, It.Value().FromStop, It.Key());
				It.RemoveCurrent();
			}
			for (auto It{ Approaching.CreateIterator() }; It; ++It) {
				if (!Entities.IsEntityValid(It.Key())) It.RemoveCurrent();
			}
		}
	}
	for (TPair<int32, FLift>& Pair : Lifts) {
		FLift& Lift{ Pair.Value };
		const CrowdLift::FCabin& Cabin{ Lift.Cabin };
		bool bHoldDoors{ false };
		// Anyone walking in (at the open stop) or out: the doors are not shut on them
		bool bPeopleInDoorway{ false };
		// Those aboard and walking in take room; the doors are held while any walks in (at the open stop) or out. Those riding to a stop (still in the cabin or
		// walking out of it) are in the way of those queued there
		int32 Aboard{ 0 };
		TArray<int32, TInlineAllocator<8>> Leaving;
		Leaving.SetNumZeroed(Lift.Queues.Num());
		for (const TPair<FMassEntityHandle, FRiderRecord>& Record : Riders) {
			if (Record.Value.LiftId != Pair.Key) continue;
			const CrowdLift::FRider& Rider{ Record.Value.Rider };
			Aboard += CrowdLift::TakesRoom(Rider) ? 1 : 0;
			if (Rider.Phase != CrowdLift::ERiderPhase::Boarding && Leaving.IsValidIndex(Rider.ToStop)) ++Leaving[Rider.ToStop];
			bHoldDoors |= Cabin.AreDoorsOpen() && CrowdLift::HoldsDoors(Rider, Cabin.Stop);
			bPeopleInDoorway |= Cabin.AreDoorsOpen() && CrowdLift::HoldsDoors(Rider, Cabin.Stop);
		}
		// The doors wait at a stop for agents on their way to it that called the cabin there
		for (const TPair<FMassEntityHandle, FApproach>& Coming : Approaching) {
			bHoldDoors |= Coming.Value.LiftId == Pair.Key && Cabin.AreDoorsOpen() && Cabin.Stop == Coming.Value.Stop;
		}
		if (!Cabin.AreDoorsOpen()) {
			Lift.LastLeavingAt = 0.f;
			Lift.LastDepartureAt = CrowdLift::NeverDeparted;
		}
		else if (Leaving.IsValidIndex(Cabin.Stop) && Leaving[Cabin.Stop] > 0) Lift.LastLeavingAt = Cabin.PhaseSeconds;
		for (int32 Stop{}; Stop < Lift.Queues.Num(); ++Stop) {
			FCrowdLiftStopQueue& Queue{ Lift.Queues[Stop] };
			// The doors are open here: the queue lets agents in while the cabin has room (those aboard or walking in take it)
			const bool bOpenHere{ Cabin.bInService && Cabin.AreDoorsOpen() && Cabin.Stop == Stop };
			// Nobody more is let in once the doors have nearly shut (one that could not get in before they shut would be put back): the window is MaxDwell less the
			// cutoff after the last rider got out (a slow exit doesn't use it up), and in any case ends AdmitCutoffSeconds before the doors' hard limit (the longest
			// they are held: an agent let in just before it has that long to walk in)
			const bool bAdmitting{ bOpenHere && CrowdLift::IsAdmitting(Cabin.PhaseSeconds, Lift.LastLeavingAt, Settings.Lift.MaxDwellSeconds - Settings.Lift.AdmitCutoffSeconds,
				Settings.Lift.MaxDwellSeconds + Settings.Lift.DoorwayGraceSeconds - Settings.Lift.AdmitCutoffSeconds) };
			// Those waiting with room for them: the doors stay for them (up to the hard limit) rather than shut on a queue
			if (bAdmitting && Queue.NumQueued() > 0 && Lift.Setup.Capacity - Aboard > 0) bPeopleInDoorway = true;
			Queue.Update(bAdmitting, Lift.Setup.Capacity - Aboard, Leaving[Stop], Lift.Setup.Capacity, Now, Settings.Gates, Settings.Lift);
			bHoldDoors |= bOpenHere && Queue.HasBoarding();
			// A queue waiting for a cabin that is busy isn't stuck, however long the cabin takes
			if (Queue.NumQueued() > 0 && Cabin.bInService && Cabin.Phase != CrowdLift::EPhase::Idle) Queue.NoteCabinBusy(Now);
			// Someone waits and its doors aren't open here: it is called (again, once it has gone off with a full cabin)
			if (Queue.NumQueued() > 0 && !bOpenHere && !Cabin.IsClosingAt(Stop)) Lift.Cabin.Call(Stop);
		}
		Lift.Cabin.Tick(DeltaTime, Settings.Lift, bHoldDoors, bPeopleInDoorway);
	}
}

void UCrowdLiftSubsystem::GetLiftIds(TArray<int32>& Out) const {
	for (const TPair<int32, FLift>& Pair : Lifts) Out.Add(Pair.Key);
}

bool UCrowdLiftSubsystem::GetCabinPose(int32 LiftId, CrowdLift::FCabinPose& OutPose, FVector& OutAnchor) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift) return false;
	OutPose = Lift->Cabin.GetPose();
	OutAnchor = Lift->Setup.CabinCentre;
	return true;
}

bool UCrowdLiftSubsystem::GetStatus(int32 LiftId, FCrowdLiftStatus& OutStatus) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift) return false;
	const CrowdLift::FCabin& Cabin{ Lift->Cabin };
	OutStatus = FCrowdLiftStatus();
	OutStatus.Phase = Cabin.Phase;
	OutStatus.Stop = Cabin.Stop;
	OutStatus.TargetStop = Cabin.TargetStop;
	OutStatus.HeightCm = Cabin.HeightCm;
	OutStatus.bInService = Cabin.bInService;
	OutStatus.CalledAtStop = Cabin.Calls;
	OutStatus.RequestedAtStop = Cabin.Requests;
	for (const FCrowdLiftStopQueue& Queue : Lift->Queues) {
		OutStatus.QueuedPerStop.Add(Queue.NumQueued());
		OutStatus.BoardingPerStop.Add(Queue.NumBoarding());
	}
	for (const TPair<FMassEntityHandle, FRiderRecord>& Rider : Riders) {
		OutStatus.RiderCount += Rider.Value.LiftId == LiftId ? 1 : 0;
	}
	return true;
}

bool UCrowdLiftSubsystem::HasPeopleUsing(int32 LiftId) const {
	for (const TPair<FMassEntityHandle, FRiderRecord>& Rider : Riders) {
		if (Rider.Value.LiftId == LiftId) return true;
	}
	for (const TPair<FMassEntityHandle, FCrowdPlannedRide>& Ride : Rides) {
		if (Ride.Value.LiftId == LiftId) return true;
	}
	for (const TPair<FMassEntityHandle, FApproach>& Approach : Approaching) {
		if (Approach.Value.LiftId == LiftId) return true;
	}
	return false;
}

bool UCrowdLiftSubsystem::SetCabinPose(int32 LiftId, const CrowdLift::FCabinPose& Pose) {
	FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift) return false;
	Lift->Cabin.SetPose(Pose);
	return true;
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
	// Its lobbies may have moved (the lift was, or turned, or a door changed ends): the spots round them are found again
	for (auto It{ WaitingSpotsOf.CreateIterator() }; It; ++It) {
		if (It.Key().Key == LiftId) It.RemoveCurrent();
	}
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
	// Let go where they stand (the processor untags them, their StateTrees plan again); those queued or let in for it forget their ride
	for (auto It{ Riders.CreateIterator() }; It; ++It) {
		if (It.Value().LiftId != LiftId) continue;
		PendingReleases.Add(It.Key());
		ToWake.Add(It.Key());
		It.RemoveCurrent();
	}
	for (auto It{ Rides.CreateIterator() }; It; ++It) {
		if (It.Value().LiftId != LiftId) continue;
		ToWake.Add(It.Key());
		It.RemoveCurrent();
	}
}

void UCrowdLiftSubsystem::RemoveLift(int32 LiftId) {
	for (auto It{ WaitingSpotsOf.CreateIterator() }; It; ++It) {
		if (It.Key().Key == LiftId) It.RemoveCurrent();
	}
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

bool UCrowdLiftSubsystem::AskToBoard(FMassEntityHandle Agent, const CrowdLift::FLeg& Leg, const FCrowdQueueAsk& Ask, FCrowdQueueSpot& OutSpot) {
	OutSpot = FCrowdQueueSpot();
	// It is here: the doors need wait for it no longer
	Approaching.Remove(Agent);
	const FLift* Lift{ Lifts.Find(Leg.LiftId) };
	// No such lift or stop (it was edited since the path search): no ride to remember
	if (!Lift || Riders.Contains(Agent) || !Lift->Queues.IsValidIndex(Leg.FromStop) || !Lift->Setup.StopHeightsCm.IsValidIndex(Leg.ToStop)) return false;
	Rides.Add(Agent, { Leg.LiftId, Leg.FromStop, Leg.ToStop });
	return AskToBoard(Leg.LiftId, Leg.FromStop, Agent, Ask, OutSpot);
}

bool UCrowdLiftSubsystem::GetRide(FMassEntityHandle Agent, FCrowdPlannedRide& OutRide) const {
	const FCrowdPlannedRide* Ride{ Rides.Find(Agent) };
	if (!Ride) return false;
	OutRide = *Ride;
	return true;
}

CrowdLift::ELegStep UCrowdLiftSubsystem::GetLegStep(FMassEntityHandle Agent) const {
	CrowdLift::FLegFacts Facts;
	Facts.bIsRider = Riders.Contains(Agent);
	if (const FCrowdPlannedRide* Ride{ Rides.Find(Agent) }) {
		Facts.bHasRide = true;
		const FLift* Lift{ Lifts.Find(Ride->LiftId) };
		if (Lift && Lift->Queues.IsValidIndex(Ride->FromStop)) {
			Facts.bAdmitted = Lift->Queues[Ride->FromStop].IsAdmitted(Agent);
			Facts.bQueued = Lift->Queues[Ride->FromStop].IsQueued(Agent);
		}
	}
	return CrowdLift::DecideLegStep(Facts);
}

bool UCrowdLiftSubsystem::IsQueuedForLift(FMassEntityHandle Agent) const {
	const FCrowdPlannedRide* Ride{ Rides.Find(Agent) };
	const FLift* Lift{ Ride ? Lifts.Find(Ride->LiftId) : nullptr };
	return Lift && Lift->Queues.IsValidIndex(Ride->FromStop) && Lift->Queues[Ride->FromStop].IsQueued(Agent);
}

bool UCrowdLiftSubsystem::GetRideQueuePlace(FMassEntityHandle Agent, FVector& OutPlace, FVector& OutInward) const {
	const FCrowdPlannedRide* Ride{ Rides.Find(Agent) };
	return Ride && GetQueuePlace(Ride->LiftId, Ride->FromStop, Agent, OutPlace, OutInward);
}

bool UCrowdLiftSubsystem::IsRideQueueWorthWaiting(FMassEntityHandle Agent, float Patience) const {
	const FCrowdPlannedRide* Ride{ Rides.Find(Agent) };
	const FLift* Lift{ Ride ? Lifts.Find(Ride->LiftId) : nullptr };
	if (!Lift || !Lift->Queues.IsValidIndex(Ride->FromStop) || !Lift->Queues[Ride->FromStop].IsQueued(Agent)) return false;
	// A busy cabin keeps its queue moving (NoteCabinBusy), so what is left is a cabin that never comes (out of service) or a queue nobody is let in from
	return !Lift->Queues[Ride->FromStop].IsJammed(GetWorld()->GetTimeSeconds(), UCrowdLaneSettings::Get().Gates.GiveUpAfter(Patience));
}

bool UCrowdLiftSubsystem::PreCall(FMassEntityHandle Agent, int32 LiftId, int32 Stop, bool bNear) {
	FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift || !Lift->Cabin.bInService || !Lift->Queues.IsValidIndex(Stop)) return false;
	// The doors wait only for an agent that is nearly there, and only while it keeps saying so (it refreshes this each second it is walking up)
	if (bNear) Approaching.Add(Agent, { LiftId, Stop, GetWorld()->GetTimeSeconds() });
	else Approaching.Remove(Agent);
	return !Lift->Cabin.IsClosingAt(Stop) && Lift->Cabin.Call(Stop);
}

bool UCrowdLiftSubsystem::BoardPlanned(FMassEntityHandle Agent, float WalkSpeed) {
	const FCrowdPlannedRide* Ride{ Rides.Find(Agent) };
	if (!Ride) return false;
	const FCrowdPlannedRide Planned{ *Ride };
	if (!Board(Agent, Planned.LiftId, Planned.FromStop, Planned.ToStop, WalkSpeed)) return false;
	Rides.Remove(Agent);
	return true;
}

void UCrowdLiftSubsystem::CancelRide(FMassEntityHandle Agent) {
	Approaching.Remove(Agent);
	FCrowdPlannedRide Ride;
	if (!Rides.RemoveAndCopyValue(Agent, Ride)) return;
	LeaveQueue(Ride.LiftId, Ride.FromStop, Agent);
}

bool UCrowdLiftSubsystem::GetQueuePlace(int32 LiftId, int32 Stop, FMassEntityHandle Agent, FVector& OutPlace, FVector& OutInward) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	FCrowdQueueSpot Spot;
	if (!Lift || !Lift->Queues.IsValidIndex(Stop) || !Lift->Setup.Lobbies.IsValidIndex(Stop) || !Lift->Queues[Stop].GetPlace(Agent, Spot)) return false;
	OutInward = Lift->Setup.InwardAt(Stop).GetSafeNormal2D();
	const FVector Left{ OutInward.Y, -OutInward.X, 0. };
	// The generic queue gives the order; where each stands is the floor there is around the door: the n-th in the queue takes the n-th of the spots (nearest the
	// door first, outside the lane those getting out use), so the queue forms in whatever space there is, and a stop boxed in by walls uses what it has
	const FCrowdLiftTuning& Tuning{ UCrowdLaneSettings::Get().Lift };
	UNavigationSystemV1* Nav{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) };
	const ANavigationData* NavData{ Nav ? Nav->GetDefaultNavDataInstance() : nullptr };
	const UWaypointHandlerSubsystem* Waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() };
	const int32 NavGeneration{ Waypoints ? Waypoints->GetNavGeneration() : INDEX_NONE };
	FWaitingSpots& Cached{ WaitingSpotsOf.FindOrAdd(TPair<int32, int32>(LiftId, Stop)) };
	if (Cached.NavGeneration != NavGeneration || Cached.bHadNavmesh != (NavData != nullptr)) {
		const auto IsFloor = [Nav, NavData](const FVector& Point) {
			// No navmesh (yet): nothing says there is no floor
			if (!Nav || !NavData) return true;
			FNavLocation Found;
			return Nav->ProjectPointToNavigation(Point, Found, FVector(30., 30., 60.), NavData) && FVector::Dist2D(Found.Location, Point) <= 30.;
		};
		CrowdLift::MakeWaitingSpots(Lift->Setup.Lobbies[Stop], OutInward, Lift->Setup.CabinSizeCm.Y * 0.5, double(Tuning.ExitLaneLengthCm), double(Tuning.ExitLaneMarginCm),
			double(Tuning.WaitingSpacingCm), double(Tuning.WaitingReachCm), 64, IsFloor, Cached.Spots);
		Cached.NavGeneration = NavGeneration;
		Cached.bHadNavmesh = NavData != nullptr;
	}
	if (Cached.Spots.IsEmpty()) {
		// No floor round the door at all: where the queue's own line puts it
		OutPlace = Lift->Setup.Lobbies[Stop] + OutInward * Spot.Along + Left * Spot.Beside;
		return true;
	}
	OutPlace = Cached.Spots[FMath::Min(Lift->Queues[Stop].CountAhead(Agent), Cached.Spots.Num() - 1)];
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
	// The far end from the door it comes in by (a stop with its door at the back fills the cabin from the front)
	const FCrowdLiftTuning& Tuning{ UCrowdLaneSettings::Get().Lift };
	const int32 Slot{ CrowdLift::ChooseSlot(Taken, Lift->Setup.Capacity, Lift->Setup.CabinSizeCm, Tuning.CabinMarginCm, ((Lift->Setup.RearDoorStops >> FMath::Clamp(FromStop, 0, 30)) & 1) != 0) };
	if (Slot == INDEX_NONE) return false;
	Lift->Queues[FromStop].Leave(Agent);
	FRiderRecord& Record{ Riders.Add(Agent) };
	Record.LiftId = LiftId;
	Record.Rider = { Agent, FromStop, ToStop, Slot, CrowdLift::ERiderPhase::Boarding, false, WalkSpeed };
	// It wants to get out at ToStop
	Lift->Cabin.Request(ToStop);
	// Tagged next frame, and no longer to be untagged (it was let go of another lift, or this one, a moment ago)
	PendingReleases.Remove(Agent);
	PendingRiders.AddUnique(Agent);
	return true;
}

bool UCrowdLiftSubsystem::GetRiderExit(FMassEntityHandle Agent, FVector& OutExit) const {
	const FRiderRecord* Record{ Riders.Find(Agent) };
	const FLift* Lift{ Record ? Lifts.Find(Record->LiftId) : nullptr };
	if (!Lift || !Lift->Setup.Lobbies.IsValidIndex(Record->Rider.ToStop)) return false;
	OutExit = Lift->Setup.Lobbies[Record->Rider.ToStop];
	return true;
}

bool UCrowdLiftSubsystem::MakeRiderContext(int32 LiftId, const CrowdLift::FRider& Rider, CrowdLift::FRiderContext& OutContext) const {
	const FLift* Lift{ Lifts.Find(LiftId) };
	if (!Lift || !Lift->Setup.Lobbies.IsValidIndex(Rider.FromStop) || !Lift->Setup.Lobbies.IsValidIndex(Rider.ToStop)) return false;
	const FCrowdLiftSetup& Setup{ Lift->Setup };
	const FCrowdLiftTuning& Tuning{ UCrowdLaneSettings::Get().Lift };
	// The cabin's frame, fixed: x towards its front end, y to the left of the way in at the front. (A stop that opens at the back is the same cabin entered from
	// the other end: its lobby, and so the entry and exit points, are on that side; the places in the cabin are the same)
	const FVector Inward{ Setup.Inward.GetSafeNormal2D() };
	const FVector Door{ -Inward };
	const FVector Left{ Inward.Y, -Inward.X, 0. };
	const FVector2D Offset{ CrowdLift::SlotOffset(Rider.Slot, Setup.Capacity, Setup.CabinSizeCm, Tuning.CabinMarginCm) };
	OutContext.CabinHeightCm = Lift->Cabin.HeightCm;
	OutContext.Slot = FVector(Setup.CabinCentre.X, Setup.CabinCentre.Y, Lift->Cabin.HeightCm) + Door * Offset.X + Left * Offset.Y;
	// Out to the lobby, spread across the doorway by the place it stood in (the leavers don't all walk the same line, nor into those queued)
	OutContext.Exit = Setup.Lobbies[Rider.ToStop] + Left * Offset.Y;
	OutContext.Entry = Setup.Lobbies[Rider.FromStop];
	OutContext.bDoorsOpenAtFrom = Lift->Cabin.bInService && Lift->Cabin.AreDoorsOpen() && Lift->Cabin.Stop == Rider.FromStop;
	OutContext.bDoorsOpenAtTo = Lift->Cabin.AreDoorsOpen() && Lift->Cabin.Stop == Rider.ToStop;
	// Only a rider in its place with the doors open at its stop asks whether it may leave
	if (Rider.Phase != CrowdLift::ERiderPhase::Riding || !OutContext.bDoorsOpenAtTo) return true;
	// One at a time, the nearest the exit first: a rider goes once every rider nearer the exit (by how far each stands from the lobby it gets out at; a tie goes by
	// place) has started walking out, and a gap after the last one started (shortened for a big cabin so that all are out before the doors' hard limit)
	int32 AheadStillAboard{ 0 };
	const auto DistanceOf = [&](int32 Slot) {
		const FVector2D At{ CrowdLift::SlotOffset(Slot, Setup.Capacity, Setup.CabinSizeCm, Tuning.CabinMarginCm) };
		return FVector::Dist2D(Setup.CabinCentre + Door * At.X + Left * At.Y, Setup.Lobbies[Rider.ToStop]);
	};
	const double MyDistance{ DistanceOf(Rider.Slot) };
	for (const TPair<FMassEntityHandle, FRiderRecord>& Other : Riders) {
		const FRiderRecord& Record{ Other.Value };
		if (Record.LiftId != LiftId || Record.Rider.Agent == Rider.Agent || Record.Rider.ToStop != Rider.ToStop || Record.Rider.Phase != CrowdLift::ERiderPhase::Riding) continue;
		const double Theirs{ DistanceOf(Record.Rider.Slot) };
		AheadStillAboard += (Theirs < MyDistance - 1. || (FMath::Abs(Theirs - MyDistance) <= 1. && Record.Rider.Slot < Rider.Slot)) ? 1 : 0;
	}
	const float Gap{ CrowdLift::LeaveGapSeconds(Tuning.LeaveStaggerSeconds, Setup.Capacity, Tuning.MaxDwellSeconds + Tuning.DoorwayGraceSeconds - Tuning.AdmitCutoffSeconds) };
	OutContext.bMayLeave = CrowdLift::CanLeaveNow(AheadStillAboard, Lift->Cabin.PhaseSeconds, Lift->LastDepartureAt, Gap);
	return true;
}

bool UCrowdLiftSubsystem::StepRider(FMassEntityHandle Agent, float DeltaSeconds, const FVector& Location, FVector& OutLocation, bool& bOutRelease) {
	bOutRelease = false;
	FRiderRecord* Record{ Riders.Find(Agent) };
	CrowdLift::FRiderContext Context;
	if (!Record) return false;
	if (!MakeRiderContext(Record->LiftId, Record->Rider, Context)) {
		// Its lift lost the stops it rode between (it was edited): let go where it stands, and its StateTree plans again
		Riders.Remove(Agent);
		ToWake.Add(Agent);
		return false;
	}
	const bool bWasBoarding{ Record->Rider.Phase == CrowdLift::ERiderPhase::Boarding };
	const CrowdLift::FRider Before{ Record->Rider };
	const CrowdLift::FRiderStep Step{ CrowdLift::StepRider(Record->Rider, Location, Context, DeltaSeconds, UCrowdLaneSettings::Get().Lift.RiderReachCm) };
	OutLocation = Step.Location;
	bOutRelease = Step.bRelease;
	const bool bStartedLeaving{ Before.Phase == CrowdLift::ERiderPhase::Riding && Record->Rider.Phase == CrowdLift::ERiderPhase::Alighting };
	if (bStartedLeaving) {
		if (FLift* Lift{ Lifts.Find(Record->LiftId) }) Lift->LastDepartureAt = Lift->Cabin.PhaseSeconds;
	}
	if (Step.bRelease) {
		const int32 LiftId{ Record->LiftId };
		Riders.Remove(Agent);
		// Let go: its StateTree plans again from where it is
		ToWake.Add(Agent);
		// Put back because the cabin left without it: the stop it asked for is nobody's now, unless another rider wants it
		if (bWasBoarding) {
			bool bWanted{ false };
			for (const TPair<FMassEntityHandle, FRiderRecord>& Other : Riders) bWanted |= Other.Value.LiftId == LiftId && Other.Value.Rider.ToStop == Before.ToStop;
			if (!bWanted) {
				if (FLift* Lift{ Lifts.Find(LiftId) }) Lift->Cabin.CancelRequest(Before.ToStop);
			}
			// It still wants the ride: standing at its lobby it asks again (planning a route from the lobby would be the lobby to itself)
			Rides.Add(Agent, { LiftId, Before.FromStop, Before.ToStop });
		}
	}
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
