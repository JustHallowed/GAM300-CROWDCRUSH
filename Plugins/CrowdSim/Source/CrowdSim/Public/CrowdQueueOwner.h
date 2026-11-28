#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdZoneTypes.h"
#include "CrowdQueueOwner.generated.h"

/**
 * What an agent does about the queue it stands in, whoever keeps that queue (a gantry's zone, a lift's stop, ...). The queues themselves are FCrowdQueue
 * (the order, the places, the turns); this is the agent-facing side: the Queue state (FQueueAtGateTask and FQueuedAtGateCondition) and Walk To Destination
 * ask UCrowdQueueDirectory, which asks the owners, so a new kind of queue is an owner that registers itself and none of the tasks change.
 */

// The verdict of an agent looking at its queue now and then
enum class ECrowdQueueLook : uint8 {
	// Keep waiting
	Stay,
	// Not worth waiting any longer: the Queue state fails (Retry, then a new route)
	GiveUp,
	// Another way does it better (another gantry of the bank): the Queue state ends and Walk To Destination plans again
	GoElsewhere
};

// Who is looking and what it knows of itself
struct FCrowdQueueLook {
	FVector Location{ FVector::ZeroVector };
	float Patience{ 0.5f };
	// Its walking speed (cm/s)
	float Speed{ 100.f };
	// The kinds of zone its personality never goes through (an input only some owners use: a gantry's choice of another gantry)
	ECrowdZoneKind BlockedZones{ ECrowdZoneKind::None };
};

/**
 * Keeps queues agents stand in. Registers with UCrowdQueueDirectory when it starts and leaves it when it ends. Read on the game thread (the tasks that ask
 * run there: the owners are world subsystems).
 */
class CROWDSIM_API ICrowdQueueOwner {
public:
	virtual ~ICrowdQueueOwner() = default;

	// Whether Agent stands in a queue of this owner (the Queue state is its)
	virtual bool IsAgentQueued(FMassEntityHandle Agent) const = 0;

	// Agent's place in its queue (at height Z) in the world and the way in from it; false if it is in none of this owner's (let in, left, never queued)
	virtual bool GetAgentQueuePlace(FMassEntityHandle Agent, double Z, FVector& OutPlace, FVector& OutInward) const = 0;

	// Agent looks at its queue (the Queue state does every QueueLookSeconds): whether it stays, gives up or goes elsewhere. May note what it learned (a zone
	// the agent gave up at is avoided for a while)
	virtual ECrowdQueueLook LookAtQueue(FMassEntityHandle Agent, const FCrowdQueueLook& Look) = 0;

	// Pure on purpose: an owner of a queue must say where its agents queue, pass or get on and off, or agents stopping to stand would choose that very place
	// (return CrowdDwell::NoneNear for one with nothing to keep clear). How far (cm) Point is from the nearest place this owner needs kept clear: where its agents queue, pass or get on and off (a gantry's or escalator's strip, a lift's
	// lobby); negative inside it, large if none is on Point's floor. Agents stopping to stand (the Dwell task) keep clear of them
	virtual float GetKeepClearDistance(const FVector& Point) const = 0;

	// Agent is no longer going where its queue leads (it gave up, or its walk ended some other way): out of the queue, and whatever it had claimed released
	virtual void AbandonQueue(FMassEntityHandle Agent) = 0;
};

/**
 * Every queue owner of the world, and the questions the tasks ask of them by agent alone. An agent is in at most one queue at a time.
 */
UCLASS()
class CROWDSIM_API UCrowdQueueDirectory : public UWorldSubsystem {
	GENERATED_BODY()

public:
	void Register(ICrowdQueueOwner* Owner) { Owners.AddUnique(Owner); }
	void Unregister(ICrowdQueueOwner* Owner) { Owners.Remove(Owner); }

	bool IsRegistered(const ICrowdQueueOwner* Owner) const { return Owners.Contains(Owner); }

	// The owner whose queue Agent stands in, null if none. An agent stands in at most one queue; were it in two, the first registered owner wins
	ICrowdQueueOwner* FindOwnerOf(FMassEntityHandle Agent) const;

	// What the tasks ask, by agent alone and over every owner: new callers go through these, not through the owning subsystem's own methods (the zone
	// subsystem's IsQueued, the lift subsystem's IsQueuedForLift), which see only their own queues
	bool IsQueued(FMassEntityHandle Agent) const { return FindOwnerOf(Agent) != nullptr; }

	// How far (cm) Point is from the nearest place any owner needs kept clear; large if none
	float GetKeepClearDistance(const FVector& Point) const;

	// Agent's place in its queue, if it is in one
	bool GetQueuePlace(FMassEntityHandle Agent, double Z, FVector& OutPlace, FVector& OutInward) const;

	// Agent looks at its queue; Stay if it is in none
	ECrowdQueueLook LookAtQueue(FMassEntityHandle Agent, const FCrowdQueueLook& Look) const;

	// Agent stops going where any queue leads: every owner lets go of it (those it isn't in have nothing to do)
	void AbandonQueue(FMassEntityHandle Agent) const;

	// Agent hands over to the queue it stands in (Walk To Destination ends while the Queue state takes it on): that owner keeps it, every other owner lets go of it
	// (a lift's queue frees the route's lane claims, a gantry's the ride it had asked for)
	void AbandonOtherQueues(FMassEntityHandle Agent) const;

private:
	// Not owned: each is a subsystem of this world and unregisters in its Deinitialize
	TArray<ICrowdQueueOwner*> Owners;
};
