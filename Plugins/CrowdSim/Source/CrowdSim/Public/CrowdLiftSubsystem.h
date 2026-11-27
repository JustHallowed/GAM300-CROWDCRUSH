#pragma once

#include "CoreMinimal.h"
#include "CrowdLiftCabin.h"
#include "CrowdLiftQueue.h"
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
	// The way into the cabin from its lobbies (world, horizontal, unit): the queue at a lobby stands back along it
	FVector Inward{ -1., 0., 0. };
	bool bInService{ true };

	bool operator==(const FCrowdLiftSetup&) const = default;
};

/**
 * Every lift's cabin in the world, advanced once a frame (a few small state machines: nothing per agent, so the cost doesn't grow with the
 * crowd). The lift objects register and update their setup here (as lane zones do with UCrowdZoneSubsystem); what agents see of a lift for
 * their costs (CrowdLift::FView) and what they ask of it (call it from a stop, ask for a stop) go through it.
 */
UCLASS()
class CROWDSIM_API UCrowdLiftSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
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

	// Agent got aboard or no longer wants the lift from Stop
	void LeaveQueue(int32 LiftId, int32 Stop, FMassEntityHandle Agent);

	// Whether Agent was let in at Stop and hasn't boarded yet
	bool IsAdmitted(int32 LiftId, int32 Stop, FMassEntityHandle Agent) const;

	// A queued agent's place in the world (on the lobby's floor) and the way in from it (towards the door); false if it isn't queued at Stop
	bool GetQueuePlace(int32 LiftId, int32 Stop, FMassEntityHandle Agent, FVector& OutPlace, FVector& OutInward) const;

	// The agents to wake (their StateTrees) since the last call, added to Out: joined, place moved, let in, at any lift
	void TakeAgentsToWake(TArray<FMassEntityHandle>& Out);

	// What an agent sees of a lift now: the cabin and the people waiting at each stop and riding (Waiting empty: nobody)
	bool GetView(int32 LiftId, CrowdLift::FView& OutView) const;

private:
	struct FLift {
		FCrowdLiftSetup Setup;
		CrowdLift::FCabin Cabin;
		// The queue at each stop, indexed like the stops
		TArray<FCrowdLiftStopQueue> Queues;
	};
	TMap<int32, FLift> Lifts;
	int32 NextId{ 0 };
};
