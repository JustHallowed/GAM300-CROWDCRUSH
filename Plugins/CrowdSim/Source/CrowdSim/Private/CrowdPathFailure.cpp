#include "CrowdPathFailure.h"

const TCHAR* CrowdPathFailure::GetName(ECrowdPathFailure Failure) {
	switch (Failure) {
		case ECrowdPathFailure::None: return TEXT("none");
		case ECrowdPathFailure::NoNavmesh: return TEXT("no_navmesh");
		case ECrowdPathFailure::NoPath: return TEXT("no_path");
		case ECrowdPathFailure::PartialPath: return TEXT("partial_path");
		case ECrowdPathFailure::GoalForbidden: return TEXT("goal_forbidden");
		case ECrowdPathFailure::LiftsNotUsed: return TEXT("lifts_not_used");
		case ECrowdPathFailure::NoPathToLobby: return TEXT("no_path_to_lobby");
		case ECrowdPathFailure::PathTooShort: return TEXT("path_too_short");
		case ECrowdPathFailure::ZoneClosed: return TEXT("zone_closed");
		case ECrowdPathFailure::NoWayOutsideZones: return TEXT("no_way_outside_zones");
		case ECrowdPathFailure::NoCorridor: return TEXT("no_corridor");
		case ECrowdPathFailure::Stuck: return TEXT("stuck");
		case ECrowdPathFailure::EndOfPartialPath: return TEXT("end_of_partial_path");
		case ECrowdPathFailure::NoLiftToAsk: return TEXT("no_lift_to_ask");
		case ECrowdPathFailure::NoTarget: return TEXT("no_target");
	}
	return TEXT("unknown");
}

const TCHAR* CrowdPathFailure::Describe(ECrowdPathFailure Failure) {
	switch (Failure) {
		case ECrowdPathFailure::None: return TEXT("No failure.");
		case ECrowdPathFailure::NoNavmesh: return TEXT("There is no navmesh where it starts.");
		case ECrowdPathFailure::NoPath: return TEXT("The path search found no path at all.");
		case ECrowdPathFailure::PartialPath: return TEXT("The path ends short of the goal: not connected on the navmesh (walled off, a gap under 0.9 m, a slope cut off by the max slope), or every way is one this agent may not take.");
		case ECrowdPathFailure::GoalForbidden: return TEXT("The goal stands in a way this agent may not take (a zone of a kind it never uses, or against a mandatory flow).");
		case ECrowdPathFailure::LiftsNotUsed: return TEXT("The path rides a lift, and routes don't use lifts (Crowd Lanes > Lift > Routes use lifts).");
		case ECrowdPathFailure::NoPathToLobby: return TEXT("The path rides a lift, but there is no whole path to the lift's lobby.");
		case ECrowdPathFailure::PathTooShort: return TEXT("The path is too short to follow.");
		case ECrowdPathFailure::ZoneClosed: return TEXT("Its way goes through a zone closed to it (one-way the other way, or against a mandatory flow) and there is no way round.");
		case ECrowdPathFailure::NoWayOutsideZones: return TEXT("It has to keep out of gantries and escalators and there is no way round them.");
		case ECrowdPathFailure::NoCorridor: return TEXT("No corridor could be made along its route.");
		case ECrowdPathFailure::Stuck: return TEXT("It stopped making progress (a jam, or pinned against a wall).");
		case ECrowdPathFailure::EndOfPartialPath: return TEXT("It walked to the end of a path that stops short of its goal: the goal isn't reachable from where it was.");
		case ECrowdPathFailure::NoLiftToAsk: return TEXT("Its route rides a lift that is gone or out of service.");
		case ECrowdPathFailure::NoTarget: return TEXT("The waypoint its step walks to is gone: it claims its step's target again.");
	}
	return TEXT("Unknown failure.");
}
