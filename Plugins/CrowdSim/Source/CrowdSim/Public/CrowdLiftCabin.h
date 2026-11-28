#pragma once

#include "CoreMinimal.h"
#include "CrowdLift.h"

/**
 * One lift's cabin: where it is and what it is doing, advanced by Tick (UCrowdLiftSubsystem ticks every lift's, once a frame: a few of
 * them, nothing per agent). No world, no actors: the doors, the dwell, the trip and where it goes next, so the timings are tested with
 * explicit values and the cost model (CrowdLift::EstimateTrip) reads what this actually does.
 *
 * It goes where it is called: an agent waiting at a stop calls it (Call), a rider asks for its stop (Request). It keeps going the way it
 * was going while a stop is pending ahead (as a lift does, so it doesn't swing between floors), turns round when there is none, and rests
 * with its doors shut when nothing is pending. A trip takes CrowdLift::TravelSeconds, the height easing in and out over it.
 */
namespace CrowdLift {
	// What a recording keeps of a cabin and puts back (CrowdReplay): where it is and what it is doing, not its setup. Calls: a bit for each stop (at most 32)
	struct CROWDSIM_API FCabinPose {
		EPhase Phase{ EPhase::Idle };
		int8 Stop{ 0 };
		int8 TargetStop{ 0 };
		int8 Direction{ 0 };
		float PhaseSeconds{ 0.f };
		float HeightCm{ 0.f };
		uint32 Calls{ 0 };
		uint32 Requests{ 0 };

		bool operator==(const FCabinPose&) const = default;
	};

	struct CROWDSIM_API FCabin {
		// The pose it is in, and puts it there (a replay's seek): the stops, speed and service are its own and stay. Stops that don't exist are left out
		FCabinPose GetPose() const;
		void SetPose(const FCabinPose& Pose);

		// The floors it serves (cm, ascending)
		TArray<float> StopHeightsCm;
		float SpeedCmPerSecond{ 100.f };
		// Whether it runs at all. Out of service it stops advancing where it is, in whatever phase it was in (nothing sets this yet: finishing
		// the trip and shutting the doors first is for whoever does)
		bool bInService{ true };

		EPhase Phase{ EPhase::Idle };
		// The stop it is at, or leaving; and the one it is going to
		int32 Stop{ 0 };
		int32 TargetStop{ 0 };
		// Seconds into the phase it is in
		float PhaseSeconds{ 0.f };
		// The height it is at (cm): at a stop's height unless it is travelling
		float HeightCm{ 0.f };
		// Which way it last went: +1 up, -1 down, 0 not yet. Set when it sets off and kept when it comes to rest: it prefers that way next
		int32 Direction{ 0 };

		// Stops somebody waits at (called it) and stops a rider asked for: it goes to them, and a stop's is answered when its doors open.
		// One entry for each stop: Setup makes them (and is the only way to change the stops), Call and Request refuse a stop it doesn't have
		TArray<bool> Calls;
		TArray<bool> Requests;

		// Sets the floors it serves (heights, cm, ascending: UCrowdLiftSubsystem's lobbies and waiting counts are indexed like them) and where it
		// starts (the first, doors shut); every call and request is dropped
		void Setup(TConstArrayView<float> InStopHeightsCm, float InSpeedCmPerSecond);

		// Somebody at Stop wants it, or a rider wants to get out at Stop. False if there is no such stop
		bool Call(int32 AtStop);
		bool Request(int32 AtStop);

		// Nobody wants AtStop any more (a rider that was put back): it is no longer a stop to go to for them
		void CancelRequest(int32 AtStop) { if (Requests.IsValidIndex(AtStop)) Requests[AtStop] = false; }

		/**
		 * Advances by DeltaSeconds. bHoldDoors: someone is still boarding or getting out, so the doors stay open past MinDwellSeconds
		 * (up to MaxDwellSeconds). bPeopleInDoorway: someone let in is walking in (or out): the doors are not shut on them, whatever MaxDwellSeconds says
		 * (up to the hard limit, MaxDwellSeconds and FCrowdLiftTuning::DoorwayGraceSeconds more), so nobody is shut out and put back. Returns true if the doors just
		 * opened (someone may get out and in now)
		 */
		bool Tick(float DeltaSeconds, const FCrowdLiftTuning& Tuning, bool bHoldDoors = false, bool bPeopleInDoorway = false);

		// Whether any stop is waiting for it
		bool HasPending() const;

		// What an agent can see of it: the phase and how long it has left, which stop. Riders and capacity are the subsystem's to fill in
		void FillView(FView& OutView, const FCrowdLiftTuning& Tuning) const;

		// Whether its doors are open (people can get out and in)
		bool AreDoorsOpen() const { return Phase == EPhase::DoorsOpen; }

		// Whether it is shutting its doors at AtStop: a call from there now would open them again, so a full cabin would never leave
		bool IsClosingAt(int32 AtStop) const { return Phase == EPhase::DoorsClosing && Stop == AtStop; }

		// How long (s) the phase it is in lasts, as Tick takes it: the doors, the trip from Stop to TargetStop, and for the doors being open
		// the least they stay (DwellLimit is how long they may). Resting: 0
		double PhaseDuration(const FCrowdLiftTuning& Tuning) const;

		// How long (s) its doors stay open: the least (MinDwellSeconds), or while someone is still boarding or getting out (bHoldDoors), up to
		// MaxDwellSeconds. UCrowdLiftSubsystem holds them while a queue has let someone in or a rider walks in or out
		static double DwellLimit(const FCrowdLiftTuning& Tuning, bool bHoldDoors);

	private:
		// The next stop it goes to from where it is, by the way it was going; INDEX_NONE if none is pending
		int32 ChooseNext() const;
		bool IsPending(int32 AtStop) const { return (Calls.IsValidIndex(AtStop) && Calls[AtStop]) || (Requests.IsValidIndex(AtStop) && Requests[AtStop]); }
		void ClearPending(int32 AtStop);
		// The doors open at AtStop
		void OpenDoors(int32 AtStop);
	};
}
