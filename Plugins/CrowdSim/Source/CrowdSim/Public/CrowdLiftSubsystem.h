#pragma once

#include "CoreMinimal.h"
#include "CrowdLiftCabin.h"
#include "CrowdLiftQueue.h"
#include "CrowdLiftRiding.h"
#include "CrowdQueueOwner.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdLiftSubsystem.generated.h"

/**
 * What a lift is, as the subsystem takes it (ACrowdLift gives it): where its stops are, how fast it goes, how many it holds and the
 * lobby in front of each door
 */
struct CROWDSIM_API FCrowdLiftSetup {
	// The floors it serves, world heights (cm), ascending
	TArray<float> StopHeightsCm;
	// The lobby at each stop (world, cm: on the floor in front of the door), indexed like StopHeightsCm
	TArray<FVector> Lobbies;
	float SpeedCmPerSecond{ 100.f };
	int32 Capacity{ 8 };
	// The cabin's centre on the floor (world, cm) and its size (cm: depth towards the door, width): where its riders stand
	FVector CabinCentre{ FVector::ZeroVector };
	FVector2D CabinSizeCm{ 200., 200. };
	// The way into the cabin from its lobbies at the stops that open at the front (world, horizontal, unit): the queue at a lobby stands back along it.
	// RearDoorStops: a bit for each stop whose door is at the back instead (the cabin has doors at both ends: a lift through to the other side), where
	// the way in is the opposite one (InwardAt)
	FVector Inward{ -1., 0., 0. };
	int32 RearDoorStops{ 0 };

	FVector InwardAt(int32 Stop) const { return (RearDoorStops >> FMath::Clamp(Stop, 0, 30)) & 1 ? -Inward : Inward; }
	bool bInService{ true };

	bool operator==(const FCrowdLiftSetup&) const = default;
};

// What a lift is doing now (UCrowdLiftSubsystem::GetStatus), for debugging tools (the layout agent's get_layout)
struct CROWDSIM_API FCrowdLiftStatus {
	CrowdLift::EPhase Phase{ CrowdLift::EPhase::Idle };
	// The stop it is at (or leaving) and the one it is going to; its height (cm)
	int32 Stop{ 0 };
	int32 TargetStop{ 0 };
	float HeightCm{ 0.f };
	bool bInService{ true };
	// Per stop: called from there, asked for by a rider, how many queue there and how many were let in and are boarding
	TArray<bool> CalledAtStop;
	TArray<bool> RequestedAtStop;
	TArray<int32> QueuedPerStop;
	TArray<int32> BoardingPerStop;
	// How many agents are aboard (walking in, riding, walking out)
	int32 RiderCount{ 0 };
};

// A ride an agent asked for: the lift and the stops (it is queued for it, let in or about to board)
struct CROWDSIM_API FCrowdPlannedRide {
	int32 LiftId{ INDEX_NONE };
	int32 FromStop{ INDEX_NONE };
	int32 ToStop{ INDEX_NONE };
};

/**
 * Every lift's cabin in the world, advanced once a frame (a few small state machines: nothing per agent, so the cost doesn't grow with the
 * crowd). The lift objects register and update their setup here (as lane zones do with UCrowdZoneSubsystem); what agents see of a lift for
 * their costs (CrowdLift::FView) and what they ask of it (call it from a stop, ask for a stop) go through it.
 *
 * Game thread only (the queues, the riders and the rides are not locked; the walk task, the Queue state and UCrowdLiftRiderProcessor all run there).
 */
UCLASS()
class CROWDSIM_API UCrowdLiftSubsystem : public UTickableWorldSubsystem, public ICrowdQueueOwner {
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// ICrowdQueueOwner: the queue at each stop. Looking at it: not worth the wait (it hasn't moved for the agent's patience) gives up; abandoning cancels the ride
	virtual bool IsAgentQueued(FMassEntityHandle Agent) const override { return IsQueuedForLift(Agent); }
	virtual bool GetAgentQueuePlace(FMassEntityHandle Agent, double, FVector& OutPlace, FVector& OutInward) const override { return GetRideQueuePlace(Agent, OutPlace, OutInward); }
	virtual ECrowdQueueLook LookAtQueue(FMassEntityHandle Agent, const FCrowdQueueLook& Look) override { return IsRideQueueWorthWaiting(Agent, Look.Patience) ? ECrowdQueueLook::Stay : ECrowdQueueLook::GiveUp; }
	virtual void AbandonQueue(FMassEntityHandle Agent) override { CancelRide(Agent); }
	// The lobby in front of each door: those waiting, getting on and getting off use it
	virtual float GetKeepClearDistance(const FVector& Point) const override;

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// Makes a lift; its id. Its cabin starts at its first stop, doors shut
	int32 AddLift(const FCrowdLiftSetup& Setup);

	// Gives a lift a new setup. The cabin is put back at its first stop, and every call and request dropped (an agent must call again), only
	// if its stops or speed changed. False if there's no such lift
	bool UpdateLift(int32 LiftId, const FCrowdLiftSetup& Setup);

	void RemoveLift(int32 LiftId);

	int32 GetNumLifts() const { return Lifts.Num(); }

	// Adds every lift's id to Out
	void GetLiftIds(TArray<int32>& Out) const;

	/**
	 * Which lift's link a path crosses from A to B (the points the path search gives for it, on the navmesh by the lobbies): the lift, and the stops
	 * of the lobbies A and B are at (From, To). The best fit (CrowdLift::MatchLink). False if it is no lift's
	 */
	bool FindLeg(const FVector& A, const FVector& B, CrowdLift::FLeg& OutLeg) const;

	// The lift's setup and cabin, null if there's no such lift
	const FCrowdLiftSetup* GetSetup(int32 LiftId) const;
	const CrowdLift::FCabin* GetCabin(int32 LiftId) const;

	// The lift's cabin pose and where its cabin stands (world, cm: how a recording tells lifts apart over a rebuilt layout); false if there's no such lift
	bool GetCabinPose(int32 LiftId, CrowdLift::FCabinPose& OutPose, FVector& OutAnchor) const;
	// Puts a lift's cabin in a pose (a replay's seek: the cabin then carries on from it). Nobody's aboard to be moved: riders are the replay's to place
	bool SetCabinPose(int32 LiftId, const CrowdLift::FCabinPose& Pose);

	// What the lift is doing now; false if there's no such lift
	bool GetStatus(int32 LiftId, FCrowdLiftStatus& OutStatus) const;

	// Whether anybody is using the lift now: aboard, or queued, let in or heading for it (a recording must not move a cabin under them)
	bool HasPeopleUsing(int32 LiftId) const;

	// Somebody at a stop wants the lift / a rider wants to get out at a stop
	bool Call(int32 LiftId, int32 Stop);
	bool Request(int32 LiftId, int32 Stop);

	/**
	 * An agent wants to ride from Stop: true if it may board (let in already, or the doors are open here with room and nobody is queued).
	 * False: it queues (the cabin is called) until it is let in or stops asking, and OutSpot is its place (cm along from the door, negative
	 * back from it, and beside its line). The queue is FCrowdQueue's, as the gantries'; Ask.Priority is CrowdLift::DisabledPriority for a
	 * disabled agent. False with OutSpot zero too when there is no such lift or stop, or it is out of service (nothing is queued then). Game thread only
	 */
	bool AskToBoard(int32 LiftId, int32 Stop, FMassEntityHandle Agent, const FCrowdQueueAsk& Ask, FCrowdQueueSpot& OutSpot);

	/**
	 * An agent whose route goes by a lift (Leg: where the path search cut it, CrowdLift::FLeg) asks to board. Remembers its ride (GetRide), so the
	 * walk task and the Queue state follow it by agent alone. Otherwise as the AskToBoard above: true if it may board (BoardPlanned), false: queued
	 */
	bool AskToBoard(FMassEntityHandle Agent, const CrowdLift::FLeg& Leg, const FCrowdQueueAsk& Ask, FCrowdQueueSpot& OutSpot);

	// The ride Agent asked for, if it hasn't boarded or given up
	bool GetRide(FMassEntityHandle Agent, FCrowdPlannedRide& OutRide) const;

	// What the walk task does next for Agent (CrowdLift::DecideLegStep)
	CrowdLift::ELegStep GetLegStep(FMassEntityHandle Agent) const;

	// Agent is queued at the stop of its ride (the Queue state is its)
	bool IsQueuedForLift(FMassEntityHandle Agent) const;

	// Agent's place in the lift's queue in the world, and the way in from it; false if it isn't queued
	bool GetRideQueuePlace(FMassEntityHandle Agent, FVector& OutPlace, FVector& OutInward) const;

	// Whether Agent's queue is worth waiting in: false once it hasn't moved for the agent's patience (FCrowdGateTuning::GiveUpAfter) or it isn't queued
	bool IsRideQueueWorthWaiting(FMassEntityHandle Agent, float Patience) const;

	// Agent is on its way to Stop's lobby: the cabin comes (once it is near: FCrowdLiftTuning::PreCallDistanceCm), and its doors wait for it there
	// (FCrowdLiftTuning::ApproachHoldSeconds) until it asks to board, gives up or is gone. Idempotent; the cabin is not called from a stop whose doors are
	// closing (they would open again on a full cabin)
	// bNear: it is close enough that the doors should wait for it (a few seconds away): the wait is only for those, refreshed each time it is asked
	bool PreCall(FMassEntityHandle Agent, int32 LiftId, int32 Stop, bool bNear);

	// Agent boards the lift it was let in at (Board with its ride); false if it wasn't let in or the cabin is full. Its ride is its rider record from here on
	bool BoardPlanned(FMassEntityHandle Agent, float WalkSpeed);

	// Agent gives up its ride: out of the queue, the ride forgotten. One already aboard stays aboard (it is let go at its stop)
	void CancelRide(FMassEntityHandle Agent);

	// Agent got aboard or no longer wants the lift from Stop
	void LeaveQueue(int32 LiftId, int32 Stop, FMassEntityHandle Agent);

	// Whether Agent was let in at Stop and hasn't boarded yet
	bool IsAdmitted(int32 LiftId, int32 Stop, FMassEntityHandle Agent) const;

	/**
	 * Agent, let in at FromStop (AskToBoard said yes and it has walked to the door), gets aboard for ToStop: it leaves the queue, takes a place in the
	 * cabin, the cabin is asked to stop at ToStop, and UCrowdLiftRiderProcessor walks it in, carries it and walks it out (it is tagged by then).
	 * False if it wasn't let in, or the cabin is full. Riding agents are no longer the queue's: the doors stay open while any is walking in or out
	 */
	bool Board(FMassEntityHandle Agent, int32 LiftId, int32 FromStop, int32 ToStop, float WalkSpeed);

	// Where Agent will be let out: the lobby of the stop it rides to; false if it is no rider. What the replay records for an agent in a cabin
	bool GetRiderExit(FMassEntityHandle Agent, FVector& OutExit) const;

	// Whether a lift has Agent aboard, in whatever stage
	bool IsRider(FMassEntityHandle Agent) const { return Riders.Contains(Agent); }

	// How many are aboard a lift or walking in (those walking out don't count: they are leaving)
	int32 GetNumAboard(int32 LiftId) const;

	// UCrowdLiftRiderProcessor: advances a rider by DeltaSeconds from Location (CrowdLift::StepRider). False if Agent rides no lift. bOutRelease: it
	// is out of the lift's hands (it isn't a rider any more)
	bool StepRider(FMassEntityHandle Agent, float DeltaSeconds, const FVector& Location, FVector& OutLocation, bool& bOutRelease);

	// The agents that boarded (to tag as riders) and those let go without the processor having stepped them out (to untag), since the last call
	void TakePendingRiders(TArray<FMassEntityHandle>& Out);
	void TakePendingReleases(TArray<FMassEntityHandle>& Out);

	// A queued agent's place in the world (on the lobby's floor) and the way in from it (towards the door); false if it isn't queued at Stop
	bool GetQueuePlace(int32 LiftId, int32 Stop, FMassEntityHandle Agent, FVector& OutPlace, FVector& OutInward) const;

	// The agents to wake (their StateTrees) since the last call, added to Out: joined, place moved, let in, at any lift
	void TakeAgentsToWake(TArray<FMassEntityHandle>& Out);

	// What an agent sees of a lift now: the cabin and the people waiting at each stop and riding (Waiting empty: nobody)
	bool GetView(int32 LiftId, CrowdLift::FView& OutView) const;

private:
	struct FRiderRecord {
		int32 LiftId{ INDEX_NONE };
		CrowdLift::FRider Rider;
	};

	// Lets go of every rider of a lift where it stands (the processor untags them)
	void ReleaseRidersOf(int32 LiftId);

	// What a step of this lift's rider needs
	bool MakeRiderContext(int32 LiftId, const CrowdLift::FRider& Rider, CrowdLift::FRiderContext& OutContext) const;

	struct FLift {
		FCrowdLiftSetup Setup;
		CrowdLift::FCabin Cabin;
		// The queue at each stop, indexed like the stops
		TArray<FCrowdLiftStopQueue> Queues;
		// Seconds into the open doors' phase at which someone was last getting out at this stop: those waiting are let in for a window after that, so a slow
		// exit doesn't use up their time
		float LastLeavingAt{ 0.f };
		// Seconds into the open doors' phase at which the last rider started walking out (far in the past when none has): the next waits a gap after it
		float LastDepartureAt{ CrowdLift::NeverDeparted };
	};
	TMap<int32, FLift> Lifts;
	// Every agent aboard any lift, by agent: walking in, aboard and walking out
	TMap<FMassEntityHandle, FRiderRecord> Riders;
	TArray<FMassEntityHandle> PendingRiders;
	TArray<FMassEntityHandle> PendingReleases;
	// Agents on their way to a lobby that called the cabin (the doors wait for them there) and when
	struct FApproach {
		int32 LiftId{ INDEX_NONE };
		int32 Stop{ INDEX_NONE };
		double Since{};
	};
	TMap<FMassEntityHandle, FApproach> Approaching;

	// The rides agents asked for and haven't boarded
	TMap<FMassEntityHandle, FCrowdPlannedRide> Rides;
	// The waiting spots of a lift's stop (CrowdLift::MakeWaitingSpots), made again when the navmesh changes
	struct FWaitingSpots {
		TArray<FVector> Spots;
		int32 NavGeneration{ INDEX_NONE };
		bool bHadNavmesh{ false };
	};
	mutable TMap<TPair<int32, int32>, FWaitingSpots> WaitingSpotsOf;

	// Agents whose StateTrees are to be woken at the end of the tick: let go of a lift
	TArray<FMassEntityHandle> ToWake;
	int32 NextId{ 0 };
};
