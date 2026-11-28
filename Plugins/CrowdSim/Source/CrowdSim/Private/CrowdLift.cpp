#include "CrowdLift.h"
#include "CrowdRoutePreference.h"

namespace {
	// How many stops strictly between A and B somebody waits at: the cabin stops there for them (each costs IntermediateStopSeconds)
	int32 StopsBetween(const CrowdLift::FView& View, int32 A, int32 B) {
		int32 Count{};
		for (int32 Stop{ FMath::Min(A, B) + 1 }; Stop < FMath::Max(A, B); ++Stop) Count += View.WaitingAt(Stop) > 0 ? 1 : 0;
		return Count;
	}
}

namespace {
	// How far a link's end may be from the lobby it is for: the navmesh is a little above the floor and a cell or two in from an edge (cm)
	constexpr double LobbyReachSideways{ 150. };
	constexpr double LobbyReachUp{ 80. };

	// How far Point is from Lobby (sideways and up, cm), or a negative number if it is too far to be at it
	double LobbyDistance(const FVector& Point, const FVector& Lobby) {
		const double Sideways{ FVector::Dist2D(Point, Lobby) }, Up{ FMath::Abs(Point.Z - Lobby.Z) };
		return Sideways <= LobbyReachSideways && Up <= LobbyReachUp ? Sideways + Up : -1.;
	}
}

double CrowdLift::MatchLink(const FVector& A, const FVector& B, const FVector& LowLobby, const FVector& HighLobby, bool& bOutAIsLow) {
	const auto Fit = [](const FVector& First, const FVector& Second, const FVector& FirstLobby, const FVector& SecondLobby) {
		const double Near{ LobbyDistance(First, FirstLobby) }, Far{ LobbyDistance(Second, SecondLobby) };
		return Near >= 0. && Far >= 0. ? Near + Far : -1.;
	};
	const double AtLow{ Fit(A, B, LowLobby, HighLobby) }, AtHigh{ Fit(A, B, HighLobby, LowLobby) };
	bOutAIsLow = AtLow >= 0. && (AtHigh < 0. || AtLow <= AtHigh);
	return bOutAIsLow ? AtLow : AtHigh;
}

float CrowdLift::RushChance(float Patience, int32 StillLeaving, int32 Capacity, const FCrowdLiftTuning& Tuning) {
	if (StillLeaving <= 0) return 1.f;
	// The less patient push in; many still leaving leave no room to, and no use
	const float Impatience{ 1.f - FMath::Clamp(Patience, 0.f, 1.f) };
	const float Room{ 1.f - FMath::Clamp(float(StillLeaving) / float(FMath::Max(Capacity, 1)), 0.f, 1.f) };
	return FMath::Clamp(Impatience * Room * Tuning.RushChanceScale, 0.f, 1.f);
}

bool CrowdLift::MayEnterNow(float Patience, int32 StillLeaving, int32 Capacity, float Roll, const FCrowdLiftTuning& Tuning) {
	return StillLeaving <= 0 || Roll < RushChance(Patience, StillLeaving, Capacity, Tuning);
}

double CrowdLift::TravelSeconds(float FromHeightCm, float ToHeightCm, float SpeedCmPerSecond, const FCrowdLiftTuning& Tuning) {
	const double Distance{ FMath::Abs(double(ToHeightCm) - double(FromHeightCm)) };
	if (Distance < 1.) return 0.;
	return Distance / FMath::Max(double(SpeedCmPerSecond), 1.) + double(Tuning.AccelerationSeconds);
}

double CrowdLift::SecondsUntilOpenAt(const FView& View, int32 Stop, const FCrowdLiftTuning& Tuning) {
	if (!View.IsValidStop(Stop) || !View.IsValidStop(View.CabinStop)) return 0.;
	const double Open{ Tuning.DoorOpenSeconds }, Close{ Tuning.DoorCloseSeconds }, Dwell{ Tuning.MinDwellSeconds };
	const double Left{ View.PhaseSecondsLeft };
	const int32 Here{ View.CabinStop };
	// When the cabin is next shut and free to leave `Here`
	double Free{};
	switch (View.Phase) {
	case EPhase::Idle:
		// Shut and waiting: it opens at its own stop, and is free to go at once from another
		if (Here == Stop) return Open;
		Free = 0.;
		break;
	case EPhase::DoorsOpen:
		if (Here == Stop) return 0.;
		Free = Left + Close;
		break;
	case EPhase::DoorsClosing:
		// It shuts, then opens again for a call at its own stop
		if (Here == Stop) return Left + Open;
		Free = Left;
		break;
	case EPhase::DoorsOpening:
		if (Here == Stop) return Left;
		Free = Left + Dwell + Close;
		break;
	case EPhase::Travelling:
	default:
		// It arrives at Here, opens for whoever is there, and is free again after the dwell
		if (Here == Stop) return Left + Open;
		Free = Left + Open + Dwell + Close;
		break;
	}
	return Free + TravelSeconds(View.StopHeightsCm[Here], View.StopHeightsCm[Stop], View.SpeedCmPerSecond, Tuning)
		+ double(StopsBetween(View, Here, Stop)) * double(Tuning.IntermediateStopSeconds) + Open;
}

CrowdLift::FTrip CrowdLift::EstimateTrip(const FView& View, int32 FromStop, int32 ToStop, int32 QueueAhead, int32 DisabledAhead, bool bDisabled,
	const FCrowdLiftTuning& Tuning) {
	FTrip Trip;
	if (!View.bInService || FromStop == ToStop || !View.IsValidStop(FromStop) || !View.IsValidStop(ToStop) || View.Capacity < 1) return Trip;
	Trip.bAvailable = true;

	// Who boards before it: everyone queuing, or for a disabled agent (who boards first) only the disabled ahead of it
	const int32 Ahead{ FMath::Max(0, bDisabled && Tuning.bDisabledBoardFirst ? DisabledAhead : QueueAhead) };
	// The room the cabin has for those queuing when it opens: the riders who stay in it take theirs
	const int32 Staying{ FMath::CeilToInt(float(FMath::Max(View.Riders, 0)) * (1.f - Tuning.RidersLeavingShare)) };
	const int32 FreeNow{ FMath::Max(1, View.Capacity - Staying) };
	// Each cabinful ahead has gone before it, the rest board first in its own
	Trip.CabinsAhead = Ahead / FreeNow;
	const int32 BoardingFirst{ Ahead % FreeNow };

	const double Travel{ TravelSeconds(View.StopHeightsCm[FromStop], View.StopHeightsCm[ToStop], View.SpeedCmPerSecond, Tuning) };
	const double Between{ double(StopsBetween(View, FromStop, ToStop)) * double(Tuning.IntermediateStopSeconds) };
	// One whole round trip a cabinful ahead costs: doors open while it fills (as long as it takes, within the dwell), shut, the trip, doors
	// open, the dwell there, shut, and back
	const double Fill{ FMath::Clamp(double(FreeNow) * double(Tuning.BoardSecondsPerPerson), double(Tuning.MinDwellSeconds), double(FMath::Max(Tuning.MaxDwellSeconds, Tuning.MinDwellSeconds))) };
	const double RoundTrip{ Fill + Tuning.DoorCloseSeconds + Travel + Between + Tuning.DoorOpenSeconds
		+ Tuning.MinDwellSeconds + Tuning.DoorCloseSeconds + Travel + Between + Tuning.DoorOpenSeconds };

	Trip.WaitSeconds = SecondsUntilOpenAt(View, FromStop, Tuning) + double(Trip.CabinsAhead) * RoundTrip + double(BoardingFirst) * double(Tuning.BoardSecondsPerPerson);
	Trip.RideSeconds = double(Tuning.DoorCloseSeconds) + Travel + Between + double(Tuning.DoorOpenSeconds);
	// Full when it boards: those who stayed (only in the first cabin; later ones start empty), those boarding first, itself
	const int32 StayingThen{ Trip.CabinsAhead == 0 ? Staying : 0 };
	Trip.FullShare = FMath::Clamp(double(StayingThen + BoardingFirst + 1) / double(View.Capacity), 0., 1.);
	return Trip;
}

double CrowdLift::DiscomfortSeconds(double FullShare, const FCrowdLiftTuning& Tuning) {
	const double Start{ FMath::Clamp(double(Tuning.CrowdedShare), 0., 0.999) };
	if (FullShare <= Start) return 0.;
	return (FMath::Min(FullShare, 1.) - Start) / (1. - Start) * double(Tuning.FullCabinDiscomfortSeconds);
}

double CrowdLift::TripCostSeconds(const FTrip& Trip, bool bDisabled, const FCrowdRoutePreference& Preference, const FCrowdLiftTuning& Tuning) {
	return Trip.WaitSeconds * double(Preference.WaitWeight)
		+ Trip.RideSeconds * double(Preference.TimeWeight)
		+ DiscomfortSeconds(Trip.FullShare, Tuning) * double(Preference.CrowdWeight)
		+ (bDisabled ? 0. : double(Tuning.OthersReluctanceSeconds) * double(Preference.TimeWeight));
}
