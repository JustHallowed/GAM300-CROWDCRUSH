// get_agents, explain_route, query_navmesh, get_log
#include "AgentTools.h"

#include "CrowdAgentInspector.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdRouteExplanation.h"
#include "Engine/World.h"
#include "LayoutAgentLogBuffer.h"
#include "LayoutEditorSystem.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "SpawnerWaypoint.h"

using namespace AgentTools;

namespace {
	constexpr int32 DefaultAgentLimit = 50;
	constexpr int32 MaxAgentLimit = 500;
	// Most path points explain_route returns
	constexpr int32 MaxPathPoints = 200;

	// query_navmesh: most points per call, and how far (m) it looks for the nearest navmesh by default and at most. A point counts as on
	// the navmesh within OnNavmeshExtent (cm) of it, as an agent standing there would be
	constexpr int32 MaxQueryPoints = 50;
	constexpr double DefaultSearchRadiusMetres = 2.0;
	constexpr double MaxSearchRadiusMetres = 20.0;
	const FVector OnNavmeshExtent(25.0, 25.0, 150.0);

	// get_log: lines given by default and at most
	constexpr int32 DefaultLogLines = 100;
	constexpr int32 MaxLogLines = 1000;

	// get_log's verbosity names, most severe first, as ELogVerbosity orders them
	const TCHAR* const VerbosityNames[] = { TEXT("fatal"), TEXT("error"), TEXT("warning"), TEXT("display"), TEXT("log"), TEXT("verbose"), TEXT("very_verbose") };
	constexpr int32 VerbosityCount = UE_ARRAY_COUNT(VerbosityNames);
	const TCHAR* GetVerbosityName(ELogVerbosity::Type Verbosity) {
		const int32 Index = int32(Verbosity) - int32(ELogVerbosity::Fatal);
		return Index >= 0 && Index < VerbosityCount ? VerbosityNames[Index] : TEXT("log");
	}

	/** The verbosity named Name (as GetVerbosityName, any case), or unset */
	TOptional<ELogVerbosity::Type> FindVerbosity(const FString& Name) {
		for (int32 Index = 0; Index < VerbosityCount; ++Index) {
			if (Name.Equals(VerbosityNames[Index], ESearchCase::IgnoreCase)) {
				return ELogVerbosity::Type(int32(ELogVerbosity::Fatal) + Index);
			}
		}
		return {};
	}

	FString GetAgentId(FMassEntityHandle Entity) {
		return FString::Printf(TEXT("%d:%d"), Entity.Index, Entity.SerialNumber);
	}

	TArray<TSharedPtr<FJsonValue>> ToJsonStrings(TConstArrayView<int32> Ids, TFunctionRef<FString(int32)> NameOf) {
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const int32 Id : Ids) Values.Add(MakeShared<FJsonValueString>(NameOf(Id)));
		return Values;
	}

	TArray<TSharedPtr<FJsonValue>> KindNames(ECrowdZoneKind Kinds) {
		TArray<TSharedPtr<FJsonValue>> Names;
		if (EnumHasAnyFlags(Kinds, ECrowdZoneKind::StandardGate)) Names.Add(MakeShared<FJsonValueString>(TEXT("standard_gantry")));
		if (EnumHasAnyFlags(Kinds, ECrowdZoneKind::Escalator)) Names.Add(MakeShared<FJsonValueString>(TEXT("escalator")));
		return Names;
	}

	TSharedRef<FJsonObject> AgentToJson(const FCrowdAgentSnapshot& Agent, const ULayoutEditorSystem& Layout, const FZoneAndLiftLabels& ZoneAndLiftLabels, double Now) {
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("id"), GetAgentId(Agent.Entity));
		Json->SetStringField(TEXT("spawner"), GetActorLabel(Layout, Agent.Spawner.Get()));
		const UCrowdPersonalityProfile* Profile = Agent.Profile.Get();
		Json->SetStringField(TEXT("personality"), Profile ? Profile->GetDisplayName() : FString());
		Json->SetBoolField(TEXT("disabled"), Agent.bDisabled);
		Json->SetBoolField(TEXT("hurried"), Agent.bHurried);
		Json->SetArrayField(TEXT("location"), ToJson(Agent.Location / CmPerMetre));
		Json->SetField(TEXT("speed"), Number(Agent.Speed / CmPerMetre, 2));
		Json->SetStringField(TEXT("state"), Agent.State);
		Json->SetStringField(TEXT("state_path"), Agent.StatePath);
		// 1-based, as validate_layout counts steps
		Json->SetNumberField(TEXT("step"), Agent.StepIndex + 1);
		Json->SetNumberField(TEXT("steps"), Agent.StepCount);
		Json->SetBoolField(TEXT("steps_done"), Agent.bStepsDone);
		Json->SetStringField(TEXT("target"), GetActorLabel(Layout, Agent.Target.Get()));
		if (Agent.Target.IsValid()) {
			Json->SetArrayField(TEXT("destination"), ToJson(Agent.Destination / CmPerMetre));
			Json->SetField(TEXT("distance_to_destination"), Number(FVector::Dist2D(Agent.Location, Agent.Destination) / CmPerMetre, 1));
		}
		Json->SetBoolField(TEXT("last_walk_failed"), Agent.bLastWalkFailed);
		if (Agent.RetryInSeconds > 0.) Json->SetField(TEXT("retry_in"), Number(Agent.RetryInSeconds, 1));
		Json->SetBoolField(TEXT("queued"), Agent.bQueued);
		Json->SetBoolField(TEXT("at_gate"), Agent.bAtGate);
		const auto ZoneLabel = [&ZoneAndLiftLabels](int32 ZoneId) { return ZoneAndLiftLabels.GetZoneLabel(ZoneId); };
		Json->SetArrayField(TEXT("route_zones"), ToJsonStrings(Agent.RouteZoneIds, ZoneLabel));
		if (!Agent.AvoidedZoneIds.IsEmpty()) {
			Json->SetArrayField(TEXT("avoided_zones"), ToJsonStrings(Agent.AvoidedZoneIds, ZoneLabel));
		}
		if (Agent.LiftStep != CrowdLift::ELegStep::NotOnALift || Agent.Ride.LiftId != INDEX_NONE) {
			TSharedRef<FJsonObject> Lift = MakeShared<FJsonObject>();
			Lift->SetStringField(TEXT("step"), CrowdLift::GetLegStepName(Agent.LiftStep));
			if (Agent.Ride.LiftId != INDEX_NONE) {
				Lift->SetStringField(TEXT("lift"), ZoneAndLiftLabels.GetLiftLabel(Agent.Ride.LiftId));
				Lift->SetNumberField(TEXT("from_stop"), Agent.Ride.FromStop);
				Lift->SetNumberField(TEXT("to_stop"), Agent.Ride.ToStop);
			}
			Json->SetObjectField(TEXT("lift"), Lift);
		}
		if (Agent.LastFailure.Reason != ECrowdPathFailure::None) {
			TSharedRef<FJsonObject> Failure = MakeShared<FJsonObject>();
			Failure->SetStringField(TEXT("reason"), CrowdPathFailure::GetName(Agent.LastFailure.Reason));
			Failure->SetStringField(TEXT("text"), CrowdPathFailure::Describe(Agent.LastFailure.Reason));
			Failure->SetField(TEXT("seconds_ago"), Number(Now - Agent.LastFailure.WorldSeconds, 1));
			Failure->SetArrayField(TEXT("location"), ToJson(Agent.LastFailure.Location / CmPerMetre));
			Failure->SetNumberField(TEXT("count"), Agent.LastFailure.FailureCount);
			Json->SetObjectField(TEXT("last_failure"), Failure);
		}
		return Json;
	}

	void IncrementCount(TSharedRef<FJsonObject>& Counts, const FString& Key) {
		const FString Name = Key.IsEmpty() ? TEXT("(none)") : Key;
		double Sum = 0.;
		Counts->TryGetNumberField(Name, Sum);
		Counts->SetNumberField(Name, Sum + 1.);
	}

	void RunGetAgents(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		TArray<FCrowdAgentSnapshot> Agents;
		if (!CrowdAgentInspector::CollectAgents(World, Agents)) {
			Done(FLayoutAgentToolResult::Error(TEXT("The crowd can't be read at this moment (Mass is processing): call again.")));
			return;
		}

		// Filters
		FString SpawnerId, PersonalityName, State;
		Args.TryGetStringField(TEXT("spawner"), SpawnerId);
		Args.TryGetStringField(TEXT("personality"), PersonalityName);
		Args.TryGetStringField(TEXT("state"), State);
		const AActor* Spawner = nullptr;
		if (!SpawnerId.IsEmpty()) {
			const FLayoutObject* Object = FindObject(Layout, SpawnerId);
			Spawner = Object ? Cast<ASpawnerWaypoint>(Object->Actor) : nullptr;
			if (!Spawner) {
				Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("No spawner with id '%s'."), *SpawnerId)));
				return;
			}
		}
		FString Error;
		FVector BoxMin, BoxMax;
		const bool bHasMin = ReadVector(Args, TEXT("box_min"), BoxMin, Error, /*bAllowXY*/ true);
		if (!Error.IsEmpty()) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}
		const bool bHasMax = ReadVector(Args, TEXT("box_max"), BoxMax, Error, /*bAllowXY*/ true);
		if (!Error.IsEmpty() || bHasMin != bHasMax) {
			Done(FLayoutAgentToolResult::Error(Error.IsEmpty() ? TEXT("Give both box_min and box_max.") : *Error));
			return;
		}
		// A box given as [x, y] spans every height
		const bool bBoxHeights = bHasMin && Args.GetArrayField(TEXT("box_min")).Num() == 3 && Args.GetArrayField(TEXT("box_max")).Num() == 3;
		const FBox Box(BoxMin.ComponentMin(BoxMax) * CmPerMetre, BoxMin.ComponentMax(BoxMax) * CmPerMetre);
		bool bFailedOnly = false;
		Args.TryGetBoolField(TEXT("failed_only"), bFailedOnly);
		int32 Limit = DefaultAgentLimit;
		Args.TryGetNumberField(TEXT("limit"), Limit);
		Limit = FMath::Clamp(Limit, 0, MaxAgentLimit);

		const FZoneAndLiftLabels ZoneAndLiftLabels(World, Layout);
		const double Now = World.GetTimeSeconds();
		TArray<TSharedPtr<FJsonValue>> List;
		TSharedRef<FJsonObject> ByState = MakeShared<FJsonObject>();
		TSharedRef<FJsonObject> BySpawner = MakeShared<FJsonObject>();
		TSharedRef<FJsonObject> ByFailure = MakeShared<FJsonObject>();
		int32 MatchingCount = 0;
		for (const FCrowdAgentSnapshot& Agent : Agents) {
			const UCrowdPersonalityProfile* Profile = Agent.Profile.Get();
			if (Spawner && Agent.Spawner.Get() != Spawner) continue;
			if (!PersonalityName.IsEmpty() && !(Profile && Profile->IsNamed(PersonalityName))) continue;
			if (!State.IsEmpty() && !Agent.State.Equals(State, ESearchCase::IgnoreCase)) continue;
			if (bFailedOnly && !Agent.bLastWalkFailed) continue;
			if (bHasMin) {
				const bool bInside = bBoxHeights ? Box.IsInsideOrOn(Agent.Location) : Box.IsInsideOrOnXY(Agent.Location);
				if (!bInside) continue;
			}
			++MatchingCount;
			IncrementCount(ByState, Agent.State);
			IncrementCount(BySpawner, GetActorLabel(Layout, Agent.Spawner.Get()));
			if (Agent.bLastWalkFailed && Agent.LastFailure.Reason != ECrowdPathFailure::None) IncrementCount(ByFailure, CrowdPathFailure::GetName(Agent.LastFailure.Reason));
			if (List.Num() < Limit) List.Add(MakeShared<FJsonValueObject>(AgentToJson(Agent, Layout, ZoneAndLiftLabels, Now)));
		}

		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetNumberField(TEXT("total"), Agents.Num());
		Result->SetNumberField(TEXT("matching"), MatchingCount);
		Result->SetObjectField(TEXT("by_state"), ByState);
		Result->SetObjectField(TEXT("by_spawner"), BySpawner);
		Result->SetObjectField(TEXT("failing_by_reason"), ByFailure);
		Result->SetArrayField(TEXT("agents"), List);
		Done(FLayoutAgentToolResult::Ok(Result));
	}

	/** A point argument: an object's id or waypoint name (where it stands), or [x, y, z] in metres (the height says which floor). Out in cm */
	bool ReadPoint(const ULayoutEditorSystem& Layout, const FJsonObject& Args, const TCHAR* Field, FVector& Out, FString& OutLabel, FString& OutError) {
		FString Id;
		if (Args.TryGetStringField(Field, Id)) {
			const FLayoutObject* Object = FindObject(Layout, Id);
			if (!Object || !Object->Actor) {
				OutError = FString::Printf(TEXT("%s: no object or waypoint '%s'."), Field, *Id);
				return false;
			}
			Out = GetBaseLocation(*Object->Actor);
			OutLabel = GetActorLabel(Layout, Object->Actor);
			return true;
		}
		FVector Metres;
		if (!ReadVector(Args, Field, Metres, OutError)) {
			if (OutError.IsEmpty()) OutError = FString::Printf(TEXT("'%s' is required: an object id or waypoint name, or [x, y, z] in metres."), Field);
			return false;
		}
		Out = Metres * CmPerMetre;
		OutLabel = FString::Printf(TEXT("(%.1f, %.1f, %.1f)"), Metres.X, Metres.Y, Metres.Z);
		return true;
	}

	TSharedRef<FJsonObject> ExplanationToJson(const FCrowdRouteExplanation& Explanation, const FRouteCheckAgent& Agent, const FZoneAndLiftLabels& ZoneAndLiftLabels, bool bPoints) {
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("agent"), Agent.Label);
		Json->SetBoolField(TEXT("reached"), Explanation.bReached);
		if (!Explanation.bReached) {
			Json->SetStringField(TEXT("failure"), CrowdPathFailure::GetName(Explanation.Failure));
			Json->SetStringField(TEXT("problem"), DescribeRouteProblem(Explanation));
			if (!Explanation.Points.IsEmpty()) Json->SetArrayField(TEXT("ends_at"), ToJson(Explanation.Points.Last() / CmPerMetre));
			Json->SetBoolField(TEXT("reached_without_blocked_zones"), Explanation.bReachedWithoutBlockedZones);
			Json->SetBoolField(TEXT("reached_ignoring_zone_rules"), Explanation.bReachedIgnoringZoneRules);
		}
		Json->SetBoolField(TEXT("start_on_navmesh"), Explanation.bStartOnNavmesh);
		Json->SetBoolField(TEXT("end_on_navmesh"), Explanation.bEndOnNavmesh);
		Json->SetBoolField(TEXT("cost_search"), Explanation.bCostSearch);
		// A path that falls short has a length and cost of its stub (a forbidden goal's cost is about FLT_MAX): only a route's are given
		if (Explanation.bReached) {
			Json->SetField(TEXT("length"), Number(Explanation.Length / CmPerMetre, 1));
			Json->SetField(TEXT("cost_seconds"), Number(Explanation.Cost / FMath::Max(Agent.Preference.WalkSpeedCmPerSecond, 1.f), 1));
		}
		TArray<TSharedPtr<FJsonValue>> Zones;
		for (const FCrowdRouteZoneRun& Run : Explanation.ZoneRuns) {
			TSharedRef<FJsonObject> Zone = MakeShared<FJsonObject>();
			Zone->SetStringField(TEXT("id"), ZoneAndLiftLabels.GetZoneLabel(Run.ZoneId));
			Zone->SetStringField(TEXT("way"), Run.Direction > 0 ? TEXT("along_line") : TEXT("against_line"));
			Zone->SetBoolField(TEXT("against_flow"), Run.bAgainstFlow);
			Zone->SetBoolField(TEXT("flow_mandatory"), Run.bFlowMandatory);
			Zone->SetArrayField(TEXT("kinds"), KindNames(Run.Kinds));
			Zones.Add(MakeShared<FJsonValueObject>(Zone));
		}
		Json->SetArrayField(TEXT("zones"), Zones);
		if (Explanation.Lift.IsValid()) {
			TSharedRef<FJsonObject> Lift = MakeShared<FJsonObject>();
			Lift->SetStringField(TEXT("lift"), ZoneAndLiftLabels.GetLiftLabel(Explanation.Lift.LiftId));
			Lift->SetNumberField(TEXT("from_stop"), Explanation.Lift.FromStop);
			Lift->SetNumberField(TEXT("to_stop"), Explanation.Lift.ToStop);
			Json->SetObjectField(TEXT("lift"), Lift);
		}
		if (bPoints) {
			TArray<TSharedPtr<FJsonValue>> Points;
			const int32 Step = FMath::Max(1, FMath::DivideAndRoundUp(Explanation.Points.Num(), MaxPathPoints));
			for (int32 Index = 0; Index < Explanation.Points.Num(); Index += Step) {
				Points.Add(MakeShared<FJsonValueArray>(ToJson(Explanation.Points[Index] / CmPerMetre)));
			}
			Json->SetArrayField(TEXT("points"), Points);
		}
		return Json;
	}

	/** The name of the nav area a navmesh location is in ("Default", "Null", ...), empty if unknown */
	FString GetAreaName(const ANavigationData& NavData, const FNavLocation& Location) {
		const ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(&NavData);
		const UClass* AreaClass = NavMesh && Location.HasNodeRef() ? NavMesh->GetAreaClass(int32(NavMesh->GetPolyAreaID(Location.NodeRef))) : nullptr;
		if (!AreaClass) {
			return FString();
		}
		FString Name = AreaClass->GetName();
		Name.RemoveFromStart(TEXT("NavArea_"));
		return Name;
	}

	void RunQueryNavmesh(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
		ANavigationData* NavData = Nav ? Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) : nullptr;
		if (!NavData) {
			Done(FLayoutAgentToolResult::Error(TEXT("There's no navmesh: place a Floor first.")));
			return;
		}
		const TArray<TSharedPtr<FJsonValue>>* PointValues = nullptr;
		if (!Args.TryGetArrayField(TEXT("points"), PointValues) || PointValues->IsEmpty() || PointValues->Num() > MaxQueryPoints) {
			Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("'points' is required: 1 to %d points [x, y, z] in metres."), MaxQueryPoints)));
			return;
		}
		double RadiusMetres = DefaultSearchRadiusMetres;
		Args.TryGetNumberField(TEXT("radius"), RadiusMetres);
		const double RadiusCm = FMath::Clamp(RadiusMetres, 0.1, MaxSearchRadiusMetres) * CmPerMetre;
		// Across by the radius; up and down only as far as "on the navmesh" looks, so it never snaps to the floor above or below
		const FVector SearchExtent(RadiusCm, RadiusCm, OnNavmeshExtent.Z);

		// Reachable from: a point or an object, by the plain shortest path (explain_route gives an agent's own)
		FVector From;
		FString FromLabel, Error;
		bool bHasFrom = false;
		if (Args.HasField(TEXT("from"))) {
			if (!ReadPoint(Layout, Args, TEXT("from"), From, FromLabel, Error)) {
				Done(FLayoutAgentToolResult::Error(Error));
				return;
			}
			bHasFrom = true;
		}

		TArray<TSharedPtr<FJsonValue>> PointAnswers;
		for (int32 Index = 0; Index < PointValues->Num(); ++Index) {
			FVector Metres;
			if (!ReadVectorValue((*PointValues)[Index], Metres)) {
				Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("Point %d isn't [x, y, z] in metres."), Index + 1)));
				return;
			}
			const FVector Point = Metres * CmPerMetre;
			TSharedRef<FJsonObject> PointAnswer = MakeShared<FJsonObject>();
			PointAnswer->SetArrayField(TEXT("point"), ToJson(Metres));
			FNavLocation OnNavmesh;
			PointAnswer->SetBoolField(TEXT("on_navmesh"), Nav->ProjectPointToNavigation(Point, OnNavmesh, OnNavmeshExtent, NavData));
			FNavLocation Nearest;
			// The search box's corners reach further than the radius: those are no nearer than it
			if (Nav->ProjectPointToNavigation(Point, Nearest, SearchExtent, NavData) && FVector::Dist2D(Point, Nearest.Location) <= RadiusCm) {
				PointAnswer->SetArrayField(TEXT("nearest"), ToJson(Nearest.Location / CmPerMetre));
				PointAnswer->SetField(TEXT("distance"), Number(FVector::Dist(Point, Nearest.Location) / CmPerMetre, 2));
				PointAnswer->SetStringField(TEXT("area"), GetAreaName(*NavData, Nearest));
				if (bHasFrom) {
					const FPathFindingResult Path = Nav->FindPathSync(FPathFindingQuery(nullptr, *NavData, From, Nearest.Location));
					const bool bReachable = Path.IsSuccessful() && !Path.IsPartial();
					PointAnswer->SetBoolField(TEXT("reachable"), bReachable);
					if (bReachable) {
						PointAnswer->SetField(TEXT("path_length"), Number(Path.Path->GetLength() / CmPerMetre, 1));
					}
				}
			}
			PointAnswers.Add(MakeShared<FJsonValueObject>(PointAnswer));
		}
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		if (bHasFrom) {
			Json->SetStringField(TEXT("from"), FromLabel);
		}
		Json->SetArrayField(TEXT("points"), PointAnswers);
		Json->SetBoolField(TEXT("navmesh_rebuilding"), IsNavmeshRebuilding(Nav));
		Done(FLayoutAgentToolResult::Ok(Json));
	}

	void RunGetLog(UWorld& World, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		FLayoutAgentLogBuffer& Buffer = FLayoutAgentLogBuffer::Get();
		// Not kept yet (no server running, e.g. a test's): from now on
		const bool bJustAttached = !Buffer.IsAttached();
		Buffer.Attach();

		// The quietest verbosity kept (ELogVerbosity counts up as lines get quieter: min_verbosity is a maximum of it)
		ELogVerbosity::Type QuietestKept = ELogVerbosity::Log;
		if (FString Name; Args.TryGetStringField(TEXT("min_verbosity"), Name)) {
			const TOptional<ELogVerbosity::Type> Found = FindVerbosity(Name);
			if (!Found) {
				TArray<FString> Known;
				for (const TCHAR* KnownName : VerbosityNames) {
					Known.Add(KnownName);
				}
				Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("Unknown min_verbosity '%s' (%s)."), *Name, *FString::Join(Known, TEXT(", ")))));
				return;
			}
			QuietestKept = *Found;
		}
		TArray<FString> Categories;
		ReadStrings(Args, TEXT("categories"), Categories);
		FString Contains;
		Args.TryGetStringField(TEXT("contains"), Contains);
		double SinceSeconds = 0.0;
		Args.TryGetNumberField(TEXT("since_seconds"), SinceSeconds);
		int32 Limit = DefaultLogLines;
		Args.TryGetNumberField(TEXT("limit"), Limit);
		Limit = FMath::Clamp(Limit, 1, MaxLogLines);

		const double Now = FPlatformTime::Seconds();
		const TArray<FLayoutAgentLogBuffer::FLine> Lines = Buffer.GetLines();
		TArray<const FLayoutAgentLogBuffer::FLine*> Matching;
		for (const FLayoutAgentLogBuffer::FLine& Line : Lines) {
			if (Line.Verbosity > QuietestKept) continue;
			if (SinceSeconds > 0.0 && Now - Line.LoggedAtSeconds > SinceSeconds) continue;
			if (!Categories.IsEmpty() && !Categories.ContainsByPredicate([&Line](const FString& Category) { return Line.Category.ToString().Equals(Category, ESearchCase::IgnoreCase); })) continue;
			if (!Contains.IsEmpty() && !Line.Text.Contains(Contains)) continue;
			Matching.Add(&Line);
		}
		// The newest Limit of them, oldest first
		TArray<TSharedPtr<FJsonValue>> Values;
		for (int32 Index = FMath::Max(0, Matching.Num() - Limit); Index < Matching.Num(); ++Index) {
			const FLayoutAgentLogBuffer::FLine& Line = *Matching[Index];
			TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetField(TEXT("seconds_ago"), Number(Now - Line.LoggedAtSeconds, 2));
			Entry->SetStringField(TEXT("category"), Line.Category.ToString());
			Entry->SetStringField(TEXT("verbosity"), GetVerbosityName(Line.Verbosity));
			Entry->SetStringField(TEXT("text"), Line.Text);
			Values.Add(MakeShared<FJsonValueObject>(Entry));
		}
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetNumberField(TEXT("matching"), Matching.Num());
		Json->SetArrayField(TEXT("lines"), Values);
		if (bJustAttached) {
			Json->SetStringField(TEXT("note"), TEXT("The log wasn't being kept (no server running): it is from now on."));
		}
		Done(FLayoutAgentToolResult::Ok(Json));
	}

	void RunExplainRoute(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		FVector From, To;
		FString FromLabel, ToLabel, Error;
		if (!ReadPoint(Layout, Args, TEXT("from"), From, FromLabel, Error) || !ReadPoint(Layout, Args, TEXT("to"), To, ToLabel, Error)) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}

		// Who walks it: a personality, a spawner's personalities, or an agent with none
		TArray<FRouteCheckAgent> Agents;
		FString PersonalityName, SpawnerId;
		if (Args.TryGetStringField(TEXT("personality"), PersonalityName) && !PersonalityName.IsEmpty()) {
			const UCrowdPersonalityProfile* Profile = FindPersonality(World, PersonalityName);
			if (!Profile) {
				Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("No personality '%s' (see list_personalities)."), *PersonalityName)));
				return;
			}
			AddRouteCheckAgents(Profile, Agents);
		} else if (Args.TryGetStringField(TEXT("spawner"), SpawnerId) && !SpawnerId.IsEmpty()) {
			const FLayoutObject* Object = FindObject(Layout, SpawnerId);
			const ASpawnerWaypoint* Spawner = Object ? Cast<ASpawnerWaypoint>(Object->Actor) : nullptr;
			if (!Spawner) {
				Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("No spawner with id '%s'."), *SpawnerId)));
				return;
			}
			Agents = GetRouteCheckAgents(*Spawner);
		} else {
			AddRouteCheckAgents(nullptr, Agents);
		}
		// Only the disabled, or only the able, if asked
		if (bool bDisabled = false; Args.TryGetBoolField(TEXT("disabled"), bDisabled)) {
			Agents.RemoveAll([bDisabled](const FRouteCheckAgent& Agent) { return Agent.Preference.bDisabled != bDisabled; });
			if (Agents.IsEmpty()) {
				Done(FLayoutAgentToolResult::Error(bDisabled ? TEXT("None of the agents checked are disabled (their personality has no disabled chance).")
					: TEXT("All of the agents checked are disabled.")));
				return;
			}
		}
		bool bPoints = false;
		Args.TryGetBoolField(TEXT("include_points"), bPoints);

		const FZoneAndLiftLabels ZoneAndLiftLabels(World, Layout);
		TArray<TSharedPtr<FJsonValue>> Routes;
		for (const FRouteCheckAgent& Agent : Agents) {
			FCrowdRouteExplanation Explanation;
			if (!ExplainRoute(World, From, To, Agent, Explanation)) {
				Done(FLayoutAgentToolResult::Error(TEXT("There's no navigation system in this world.")));
				return;
			}
			Routes.Add(MakeShared<FJsonValueObject>(ExplanationToJson(Explanation, Agent, ZoneAndLiftLabels, bPoints)));
		}
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetStringField(TEXT("from"), FromLabel);
		Result->SetStringField(TEXT("to"), ToLabel);
		Result->SetArrayField(TEXT("routes"), Routes);
		Result->SetBoolField(TEXT("navmesh_rebuilding"), IsNavmeshRebuilding(FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World)));
		Done(FLayoutAgentToolResult::Ok(Result));
	}
}

void AgentTools::RegisterDebugTools(FMcpServer& Server) {
	AddLayoutTool(Server, TEXT("get_agents"), *FString::Printf(
		TEXT("What the crowd's agents are doing now: per agent its id, spawner, personality, disabled / hurried, location, speed (m/s), "
			"state (the ST_Crowd state: Walk, Queue, Retry, Dwell, ...), step (1-based, of steps) and target waypoint, distance to its destination, whether its "
			"last walk failed (last_failure: reason, text, seconds_ago, where, how many times), retry_in, whether it is queued or at a gantry, "
			"the zones its route takes lanes in and avoids, and its lift ride (step: asking / queued / boarding / riding). Also counts by "
			"state, by spawner, and of failing agents by reason. Filters: spawner (id), personality (name), state, failed_only, a box "
			"(box_min, box_max: [x, y] for every height, or [x, y, z]); limit (default %d, at most %d) caps the list, not the counts. "
			"Use it during or after run_simulation to see why agents don't arrive; explain_route then says why a route fails."),
			DefaultAgentLimit, MaxAgentLimit),
		*FString::Printf(TEXT(R"({"type":"object","properties":{
			"spawner":{"type":"string"},
			"personality":{"type":"string"},
			"state":{"type":"string"},
			"failed_only":{"type":"boolean"},
			"box_min":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":3},
			"box_max":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":3},
			"limit":{"type":"integer","minimum":0,"maximum":%d}
		}})"), MaxAgentLimit),
		RunGetAgents);

	AddLayoutTool(Server, TEXT("explain_route"),
		TEXT("The route an agent would plan from one place to another, with its own path search and costs (as its personality weighs "
			"them; a typical agent of it, mid-range traits), or why it has none. from / to: an object id or waypoint name, or [x, y, z] m (the height picks the floor). "
			"Who walks: personality (a name; a profile with disabled agents is checked as able and as disabled), or spawner (each "
			"personality it gives), or neither (an agent with no personality); disabled: true / false keeps only those. Per agent: reached, "
			"length (m), cost_seconds (how long it feels to it), the zones it runs along (way along / against its line, against_flow, flow_mandatory, kinds), "
			"the lift it rides; not reached: failure, problem (what stands in the way: a kind of zone it never uses, a mandatory flow, or a "
			"navmesh that doesn't connect), ends_at (where its path stops), reached_without_blocked_zones, reached_ignoring_zone_rules. "
			"include_points adds the path. Changes nothing; lanes, queues and alternating zones as they are at the moment aren't in it."),
		TEXT(R"({"type":"object","required":["from","to"],"properties":{
			"from":{"oneOf":[{"type":"string"},{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3}]},
			"to":{"oneOf":[{"type":"string"},{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3}]},
			"personality":{"type":"string"},
			"spawner":{"type":"string"},
			"disabled":{"type":"boolean"},
			"include_points":{"type":"boolean"}
		}})"),
		RunExplainRoute);

	AddLayoutTool(Server, TEXT("query_navmesh"), *FString::Printf(
		TEXT("Where agents can stand: for each point [x, y, z] m (up to %d), on_navmesh (within 0.25 m across and 1.5 m up or down), the nearest "
			"navmesh point on its floor within radius m (default %g, at most %g) with its distance and nav area, and with from (an object id or waypoint "
			"name, or [x, y, z]) whether that point is reachable from it by the plain shortest path and how far (explain_route gives an "
			"agent's own route). E.g. check a lift's lobbies (get_layout: lobbies) or a doorway; capture_view navmesh=true shows it all."),
			MaxQueryPoints, DefaultSearchRadiusMetres, MaxSearchRadiusMetres),
		*FString::Printf(TEXT(R"({"type":"object","required":["points"],"properties":{
			"points":{"type":"array","minItems":1,"maxItems":%d,"items":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3}},
			"radius":{"type":"number","exclusiveMinimum":0,"maximum":%g},
			"from":{"oneOf":[{"type":"string"},{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3}]}
		}})"), MaxQueryPoints, MaxSearchRadiusMetres),
		RunQueryNavmesh);

	AddTool(Server, TEXT("get_log"), *FString::Printf(
		TEXT("The game's recent log lines (the last %d kept since the server started): seconds_ago, category (e.g. LogCrowdZones, "
			"LogNavigation, LogLayoutAgent), verbosity and text, oldest first. Filters: min_verbosity (error, warning, display, log "
			"(default), verbose: that and more severe), categories, contains (text), since_seconds; limit (default %d, at most %d) keeps "
			"the newest. Verbose lines only appear for categories logging at that level (console: log <Category> Verbose)."),
			FLayoutAgentLogBuffer::Capacity, DefaultLogLines, MaxLogLines),
		*FString::Printf(TEXT(R"({"type":"object","properties":{
			"min_verbosity":{"type":"string","enum":["fatal","error","warning","display","log","verbose","very_verbose"]},
			"categories":{"type":"array","items":{"type":"string"}},
			"contains":{"type":"string"},
			"since_seconds":{"type":"number","exclusiveMinimum":0},
			"limit":{"type":"integer","minimum":1,"maximum":%d}
		}})"), MaxLogLines),
		RunGetLog);
}
