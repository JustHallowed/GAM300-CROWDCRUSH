#pragma once

#include "CoreMinimal.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneTypes.h"
#include "Dom/JsonObject.h"
#include "McpServer.h"

class AActor;
class ASpawnerWaypoint;
class AStaticMeshActor;
class UCrowdPersonalityProfile;
class ULayoutEditorSystem;
class UNavigationSystemV1;
class UWorld;
struct FControllerEntry;
struct FCrowdRouteExplanation;
struct FLayoutObject;

// What the tool groups share. The API is in metres and degrees; Unreal works in centimetres.
// An object's "location" is the point it stands on (bottom centre), as the layout editor places objects.
namespace AgentTools {
	inline constexpr double CmPerMetre = 100.0;

	// Each tool group adds its tools (LayoutTools.cpp, CrowdTools.cpp, SimulationTools.cpp, CaptureTool.cpp, FileTools.cpp,
	// SettingsTools.cpp, FloorplanTools.cpp, DebugTools.cpp; RouteCheck.cpp has what validate_layout and explain_route share)
	void RegisterLayoutTools(FMcpServer& Server);
	void RegisterCrowdTools(FMcpServer& Server);
	void RegisterSimulationTools(FMcpServer& Server);
	void RegisterCaptureTool(FMcpServer& Server);
	void RegisterFileTools(FMcpServer& Server);
	void RegisterSettingsTools(FMcpServer& Server);
	void RegisterFloorplanTools(FMcpServer& Server);
	void RegisterDebugTools(FMcpServer& Server);

	/** Ends a run_simulation still running, answering it with Reason as an error (LayoutAgentTools::CancelPendingCalls). */
	void CancelActiveRun(const FString& Reason);

	/** Adds a tool whose arguments are described by SchemaJson (a JSON Schema object, as text). */
	void AddTool(FMcpServer& Server, const TCHAR* Name, const TCHAR* Description, const TCHAR* SchemaJson, FLayoutAgentToolRun Run);

	/** A tool that works on the open layout: fails with a message (e.g. the start menu is showing) when there is none. */
	using FLayoutToolRun = TFunction<void(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done)>;
	void AddLayoutTool(FMcpServer& Server, const TCHAR* Name, const TCHAR* Description, const TCHAR* SchemaJson, FLayoutToolRun Run);

	/** The open level's layout editor, or null with OutError set (e.g. the start menu is showing). */
	ULayoutEditorSystem* GetLayout(UWorld& World, FString& OutError);

	/** The object whose id (its list name, e.g. Wall_3) or waypoint name (e.g. Gantry_A) is Id, or null. */
	const FLayoutObject* FindObject(const ULayoutEditorSystem& Layout, const FString& Id);

	/** The id the tools use for Actor (its list name), or empty if it isn't a layout object. */
	FString GetObjectId(const ULayoutEditorSystem& Layout, const AActor* Actor);

	/**
	 * How the tools name Actor in what they report: a layout object's name (a waypoint's or spawner's own, else its id: FindObject takes
	 * both), a waypoint's name, else the actor's; empty for null.
	 */
	FString GetActorLabel(const ULayoutEditorSystem& Layout, const AActor* Actor);

	/**
	 * Kind of objects of a type: "block", "waypoint", "spawner", "gate", "density_area", "lane_zone", "escalator", "gantry",
	 * "lift" or "level" (the level's own objects).
	 */
	FString GetKind(const ULayoutEditorSystem& Layout, int32 TypeIndex);

	/** A lane zone's flow as the tools name it: two_way, one_way or alternating */
	const TCHAR* GetFlowName(ECrowdLaneFlow Flow);

	/** The flow named Name (as GetFlowName, any case), or unset */
	TOptional<ECrowdLaneFlow> FindFlow(const FString& Name);

	/** Everything the tools can read and set on an object, as JSON. */
	TSharedRef<FJsonObject> DescribeObject(const ULayoutEditorSystem& Layout, const FLayoutObject& Object);

	/** The point Actor stands on, in cm (its pivot minus ULayoutEditorSystem::GetPivotHeightAboveBase). */
	FVector GetBaseLocation(const AActor& Actor);

	/** Moves Actor so it stands on Base (cm). */
	void SetBaseLocation(AActor& Actor, const FVector& Base);

	/** Value rounded to Decimals places, written as short as it is (0.94, not 0.93999999999999995): fewer tokens for the agent. */
	TSharedRef<FJsonValue> Number(double Value, int32 Decimals = 3);

	/** A vector in metres as a JSON array, rounded to the millimetre. */
	TArray<TSharedPtr<FJsonValue>> ToJson(const FVector& Metres);
	TArray<TSharedPtr<FJsonValue>> ToJson(const FVector2D& Metres);

	/** Strings as a JSON array */
	TArray<TSharedPtr<FJsonValue>> ToJson(const TArray<FString>& Strings);

	/** Whole numbers (counts) as a JSON array */
	TArray<TSharedPtr<FJsonValue>> ToJson(const TArray<int32>& Numbers);

	/**
	 * Reads Field as an array of numbers: 3 for a FVector (2 allowed when bAllowXY, Z then 0), 2 for a FVector2D.
	 * False if the field is absent (OutError empty) or malformed (OutError set).
	 */
	bool ReadVector(const FJsonObject& Args, const TCHAR* Field, FVector& Out, FString& OutError, bool bAllowXY = false);
	bool ReadVector2D(const FJsonObject& Args, const TCHAR* Field, FVector2D& Out, FString& OutError);

	/** Value as [x, y, z] (three finite numbers), or false. For points inside a list */
	bool ReadVectorValue(const TSharedPtr<FJsonValue>& Value, FVector& Out);

	/**
	 * Whether the navmesh may still change from what the tools see: a rebuild running, or changes queued for one (dirty areas: an object
	 * placed a moment ago). What every tool reports as navmesh_rebuilding
	 */
	bool IsNavmeshRebuilding(UNavigationSystemV1* Nav);

	/** Field as an array of strings, or false if absent or not one. */
	bool ReadStrings(const FJsonObject& Args, const TCHAR* Field, TArray<FString>& Out);

	/** Lets go of the editor's gizmo and selection before objects are deleted or re-created (UImGuiSystem::ReleaseSelection). */
	void ReleaseEditorSelection(UWorld& World);

	/** A spawner step as JSON: {type: walk/end/loop/queue, mode: NAME/SET, target, target_class: waypoint/spawner}. */
	TSharedRef<FJsonObject> StepToJson(const FControllerEntry& Step);

	/**
	 * A step from JSON (as StepToJson). A NAME step without target_class targets the waypoint of that name, or the
	 * spawner of that name if there's no such waypoint (looked up in World). A step may have no target yet (as one added
	 * in the editor): the spawner then waits. False with OutError if it's malformed.
	 */
	bool StepFromJson(UWorld& World, const FJsonObject& Json, FControllerEntry& OutStep, FString& OutError);

	/** The shared personality (UCrowdPersonalityLibrary) with this id or name (any case), else the first made from
	 *  the PP_* asset of that name or path (e.g. "PP_Tourist"), or null. */
	UCrowdPersonalityProfile* FindPersonality(UWorld& World, const FString& NameOrId);

	/** The level's default platform (the empty station's 300 x 300 m floor): its largest flat block whose top is at the ground, or null */
	AStaticMeshActor* FindDefaultPlatform(const ULayoutEditorSystem& Layout);

	/** Whether the placed objects reach past the default platform across (it was fitted to a smaller layout); false without one */
	bool IsLayoutPastDefaultPlatform(const ULayoutEditorSystem& Layout);

	/** The labels (GetActorLabel) of the lane zones and lifts by their ids in the zone and lift subsystems, for one report */
	struct FZoneAndLiftLabels {
		FZoneAndLiftLabels(UWorld& World, const ULayoutEditorSystem& Layout);

		// The label of a zone or lift, or "zone 3" / "lift 1" if no actor has that id
		FString GetZoneLabel(int32 ZoneId) const;
		FString GetLiftLabel(int32 LiftId) const;

	private:
		TMap<int32, FString> ZoneLabelById;
		TMap<int32, FString> LiftLabelById;
	};

	/** An agent whose routes a check plans (explain_route, validate_layout): a typical agent of a personality, and how it weighs routes */
	struct FRouteCheckAgent {
		// Its personality's name, "(disabled)" added for the disabled agents of a profile that has both
		FString Label;
		FCrowdRoutePreference Preference;
	};

	/** Profile's typical agents (null: an agent with no personality): an able one unless all are disabled, and a disabled one if any are. */
	void AddRouteCheckAgents(const UCrowdPersonalityProfile* Profile, TArray<FRouteCheckAgent>& Out);

	/** The typical agents of each personality Spawner gives (its mix, or its one personality). */
	TArray<FRouteCheckAgent> GetRouteCheckAgents(const ASpawnerWaypoint& Spawner);

	/** The route Agent would plan from Start to End (cm), or why it has none (UBaseControllerProcessor::ExplainPath). False: no navigation system */
	bool ExplainRoute(UWorld& World, const FVector& Start, const FVector& End, const FRouteCheckAgent& Agent, FCrowdRouteExplanation& Out);

	/** What stands in the way of a route that isn't reached, in a sentence for the agent (empty if it is reached). */
	FString DescribeRouteProblem(const FCrowdRouteExplanation& Explanation);
}
