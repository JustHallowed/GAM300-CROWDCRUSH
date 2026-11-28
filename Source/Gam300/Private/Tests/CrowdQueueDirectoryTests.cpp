// Automation tests for the queue directory: the agent-facing side of every queue (UCrowdQueueDirectory, ICrowdQueueOwner), with a made-up owner and the real
// lift subsystem

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdLiftSubsystem.h"
#include "CrowdQueueOwner.h"
#include "CrowdZoneSubsystem.h"

namespace {
	// A queue of no kind that the tasks know nothing about: the agents it lists are queued at its one place, and it answers a look as it was told to
	class FMadeUpQueue : public ICrowdQueueOwner {
	public:
		TSet<FMassEntityHandle> Queued;
		ECrowdQueueLook Verdict{ ECrowdQueueLook::Stay };
		int32 Looks{ 0 };
		int32 Abandoned{ 0 };

		virtual bool IsAgentQueued(FMassEntityHandle Agent) const override { return Queued.Contains(Agent); }
		virtual bool GetAgentQueuePlace(FMassEntityHandle Agent, double Z, FVector& OutPlace, FVector& OutInward) const override {
			if (!Queued.Contains(Agent)) return false;
			OutPlace = FVector(1., 2., Z);
			OutInward = FVector(0., 1., 0.);
			return true;
		}
		virtual float GetKeepClearDistance(const FVector&) const override { return TNumericLimits<float>::Max(); }
		virtual ECrowdQueueLook LookAtQueue(FMassEntityHandle, const FCrowdQueueLook&) override { ++Looks; return Verdict; }
		virtual void AbandonQueue(FMassEntityHandle Agent) override { ++Abandoned; Queued.Remove(Agent); }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushQueueDirectory, "CrowdCrush.Queue.Directory", CC_TEST_FLAGS)
bool FCrowdCrushQueueDirectory::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdQueueDirectory* Directory = TestWorld.World->GetSubsystem<UCrowdQueueDirectory>();
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Directory"), Directory) || !TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	const FMassEntityHandle A(1, 1), B(2, 1), Nobody(9, 1);
	FCrowdQueueLook Look;

	// The two real owners register themselves (a gantry's queue without them would silently stop working)
	TestTrue(TEXT("The zone subsystem is registered"), Directory->IsRegistered(Zones));
	TestTrue(TEXT("The lift subsystem is registered"), Directory->IsRegistered(Lifts));
	FCrowdLiftSetup Setup;
	Setup.StopHeightsCm = { 20.f, 470.f };
	Setup.Lobbies = { FVector(200., 0., 20.), FVector(200., 0., 470.) };
	Setup.Inward = FVector(-1., 0., 0.);
	Setup.Capacity = 1;
	const int32 Id = Lifts->AddLift(Setup);
	FCrowdQueueAsk Ask;
	Ask.Along = -300.;
	Ask.PersonalSpace = 30.f;
	Ask.Speed = 100.f;
	Ask.Seed = 1;
	FCrowdQueueSpot Spot;
	TestFalse(TEXT("A queues at the lift's top stop (the doors are shut)"), Lifts->AskToBoard(Id, 1, A, Ask, Spot));
	TestFalse(TEXT("A joined the stop's queue without a ride: the lift owner knows agents by their ride, so the directory does not have A"), Directory->IsQueued(A));
	Lifts->LeaveQueue(Id, 1, A);
	CrowdLift::FLeg Leg;
	Leg.LiftId = Id;
	Leg.FromStop = 1;
	Leg.ToStop = 0;
	TestFalse(TEXT("B asks for a ride and queues"), Lifts->AskToBoard(B, Leg, Ask, Spot));
	TestTrue(TEXT("The directory finds B's queue: the lift's"), Directory->FindOwnerOf(B) == static_cast<ICrowdQueueOwner*>(Lifts));
	FVector Place, Inward;
	TestTrue(TEXT("... and B's place in it"), Directory->GetQueuePlace(B, 470., Place, Inward) && FMath::IsNearlyEqual(Place.Z, 470.));
	TestEqual(TEXT("B has only just joined: it stays"), Directory->LookAtQueue(B, Look), ECrowdQueueLook::Stay);
	TestFalse(TEXT("An agent in no queue has no owner"), Directory->IsQueued(Nobody));
	TestEqual(TEXT("... and looking is staying"), Directory->LookAtQueue(Nobody, Look), ECrowdQueueLook::Stay);

	// Abandoning (the agent no longer goes where the queue leads): every owner lets go of it
	Directory->AbandonQueue(B);
	TestFalse(TEXT("B abandoned: out of the lift's queue"), Directory->IsQueued(B));

	// A made-up owner is found like the real ones, without the tasks knowing it
	FMadeUpQueue Made;
	Directory->Register(&Made);
	Made.Queued.Add(A);
	TestTrue(TEXT("The made-up queue has A"), Directory->FindOwnerOf(A) == &Made);
	TestTrue(TEXT("Its place comes by the directory"), Directory->GetQueuePlace(A, 7., Place, Inward) && Place.Equals(FVector(1., 2., 7.)));
	Made.Verdict = ECrowdQueueLook::GiveUp;
	TestEqual(TEXT("A look goes to its owner, which says give up"), Directory->LookAtQueue(A, Look), ECrowdQueueLook::GiveUp);
	Made.Verdict = ECrowdQueueLook::GoElsewhere;
	TestEqual(TEXT("... or go elsewhere"), Directory->LookAtQueue(A, Look), ECrowdQueueLook::GoElsewhere);
	TestEqual(TEXT("Each look reached it once"), Made.Looks, 2);
	Directory->AbandonQueue(A);
	TestTrue(TEXT("Abandoning reaches it"), Made.Abandoned == 1 && !Directory->IsQueued(A));
	Directory->Unregister(&Made);
	Made.Queued.Add(A);
	TestFalse(TEXT("Unregistered, it is not asked any more"), Directory->IsQueued(A));
	return true;
}

// Walk To Destination handing over to the Queue state: the queue the agent stands in keeps it, every other owner lets go of it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushQueueHandover, "CrowdCrush.Queue.Handover", CC_TEST_FLAGS)
bool FCrowdCrushQueueHandover::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdQueueDirectory* Directory = TestWorld.World->GetSubsystem<UCrowdQueueDirectory>();
	if (!TestNotNull(TEXT("Directory"), Directory)) return false;
	FMadeUpQueue Current, Other;
	Directory->Register(&Current);
	Directory->Register(&Other);
	const FMassEntityHandle A(1, 1);
	Current.Queued.Add(A);
	Directory->AbandonOtherQueues(A);
	TestEqual(TEXT("The queue it stands in is left alone"), Current.Abandoned, 0);
	TestEqual(TEXT("The other owner is told to let go of it"), Other.Abandoned, 1);
	TestTrue(TEXT("It still stands in its queue"), Directory->FindOwnerOf(A) == &Current);
	// Ended any other way (not handed over): every owner lets go
	Directory->AbandonQueue(A);
	TestTrue(TEXT("Every owner was told"), Current.Abandoned == 1 && Other.Abandoned == 2);
	TestFalse(TEXT("... and it is in no queue"), Directory->IsQueued(A));
	// In no queue at all: handing over lets go everywhere
	Directory->AbandonOtherQueues(A);
	TestTrue(TEXT("In no queue, all are told"), Current.Abandoned == 2 && Other.Abandoned == 3);
	Directory->Unregister(&Current);
	Directory->Unregister(&Other);
	return true;
}

#endif
