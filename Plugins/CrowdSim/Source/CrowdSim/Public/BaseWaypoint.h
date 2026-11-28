// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BaseWaypoint.generated.h"

// This class is only for filter purposes. It does not and will not do anything. Please use the other derived waypoint classes instead.
UCLASS(Abstract)
class CROWDSIM_API ABaseWaypoint : public AActor
{
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	ABaseWaypoint();

	//Name spawner steps use to target this waypoint which is registered in BeginPlay
	//If empty or taken by another waypoint it becomes <Class>_<n>, the first number not in use, given in BeginPlay order. The layout editor sets it when it loads a layout.
	//Setting it after BeginPlay does nothing: rename with SetWaypointName. GetWaypointName is the name in use.
	UPROPERTY(EditAnywhere, Category = "Waypoint")
	FString WaypointName;

	//The name it is registered under, from BeginPlay on (empty before).
	const FString& GetWaypointName() const { return registeredName; }

	//Renames it (name trimmed). Before BeginPlay it only sets WaypointName. After, it re-registers under the new name
	//(UWaypointHandlerSubsystem::RenameWaypoint: the old name stays an alias) and returns false, changing nothing, for an
	//empty name or one another waypoint of its class holds. Spawner steps naming the old name aren't changed here
	bool SetWaypointName(const FString& name);

	//True while it is on UWaypointHandlerSubsystem's list, from BeginPlay to EndPlay: only then can steps find it and sets hold it
	bool IsWaypointRegistered() const { return !registeredName.IsEmpty(); }

	//Sets it is in (e.g. "Gantry"): a spawner step in SET mode sends each agent to a random waypoint of the set.
	UPROPERTY(EditAnywhere, Category = "Waypoint")
	TArray<FString> WaypointSets;

	//Leaves the sets it's in and joins these (names trimmed, empty and repeated ones dropped). Before BeginPlay it only sets WaypointSets
	void SetWaypointSets(const TArray<FString>& sets);

	//Leaves the sets in toLeave and joins the ones in toJoin, keeping all its other sets (editing the sets several points share)
	void LeaveAndJoinSets(const TArray<FString>& toLeave, const TArray<FString>& toJoin);

	//Trimmed, without empty or repeated names
	static TArray<FString> CleanSetNames(const TArray<FString>& sets);

	//The sets every one of the waypoints is in, in the first one's order (empty if there are no waypoints)
	static TArray<FString> FindSharedSets(TConstArrayView<ABaseWaypoint*> waypoints);

	//Change the groups these waypoints all share to this list. Each waypoint keeps its other groups
	static void SetSharedSets(TConstArrayView<ABaseWaypoint*> waypoints, const TArray<FString>& sets);

	//The class is register under UWaypointHandlerSubsystem. A Blueprint child (e.g. waypointbp) registers under its parent class, so it's found with the other waypoints
	UClass* GetRegisteredClass() const;

	//Where agents walk to: the position it last stood still at for SettleTime, so a drag only counts once it's let go.
	//When it settles somewhere new (moved or turned), Tick calls UWaypointHandlerSubsystem::MovedWaypoint so agents heading here follow
	const FVector& GetSettledLocation() const { return settledLocation; }

	//Its settled location and yaw (no pitch, roll or scale): the frame its arrival area is in
	FTransform GetSettledPose() const { return FTransform(FRotator(0., settledYaw, 0.), settledLocation); }

	// A random spot in its arrival area, drawn from Random (an agent's FCrowdAgentFragment::Random). The area is centred on
	// its settled location and turned with its settled yaw: length along its forward (X), width across. Not scaled
	FVector GetRandomDespawnLocation(const FRandomStream& Random) const {
		const double halfLength{ despawnLength * 50. };
		const double halfWidth{ despawnWidth * 50. };
		const double x{ Random.FRandRange(-halfLength, halfLength) };	// Two statements: argument order is unspecified
		const double y{ Random.FRandRange(-halfWidth, halfWidth) };
		return GetSettledPose().TransformPosition(FVector(x, y, 0.));
	}

	// Same, unseeded (the disabled UControllerFloorProcessor)
	FVector GetRandomDespawnLocation() const {
		return GetRandomDespawnLocation(FRandomStream(FMath::Rand32()));
	}

	// Where an agent's spot (its Destination) goes when the waypoint has moved or turned from fromPose:
	// the same place in the area, pulled into the area as it is now (which may have changed). No random draw, so each agent keeps its own spot
	FVector FollowSpot(const FVector& spot, const FTransform& fromPose) const;

	inline bool IsWithin(const FVector& Location, const FVector& Destination, float multiplier = 1.f) const { 
		return FVector::Dist2D(Location, Destination) <= (arrivalTolerance * 100.f * multiplier)
			&& FMath::Abs(Location.Z - Destination.Z) <= (sameFloorHeight * 100.f);
	}

	// Close enough that an agent the crowd won't let any closer has arrived (Walk To Destination's stuck check): within
	// crowdArrivalRadius of its destination, on the same floor
	inline bool IsWithinCrowdArrival(const FVector& Location, const FVector& Destination) const {
		return FVector::Dist2D(Location, Destination) <= crowdArrivalRadius * 100.f
			&& FMath::Abs(Location.Z - Destination.Z) <= sameFloorHeight * 100.f;
	}

	// Sets the arrival area (length along its forward, width across) and the arrival tolerance, clamped to the limits below
	void SetArrivalArea(float length, float width) {
		despawnLength = FMath::Clamp(length, 0.f, MaxArrivalAreaSize);
		despawnWidth = FMath::Clamp(width, 0.f, MaxArrivalAreaSize);
	}
	void SetArrivalTolerance(float tolerance) {
		arrivalTolerance = FMath::Clamp(tolerance, MinArrivalTolerance, MaxArrivalTolerance);
	}

	//Seconds it must stand still after a move before agents are sent to the new position
	static constexpr float SettleTime{ 0.2f };
	//Degrees of yaw that count as turned
	static constexpr double YawTolerance{ 1e-3 };

	// Arrival area and tolerance (m): defaults (also FLayoutObjectState's) and limits (layout editor, layout files, layout agent)
	static constexpr float DefaultArrivalAreaSize{ 1.f };	// Length and width
	static constexpr float DefaultArrivalTolerance{ 0.2f };
	static constexpr float MaxArrivalAreaSize{ 50.f };
	static constexpr float MinArrivalTolerance{ 0.1f };
	static constexpr float MaxArrivalTolerance{ 5.f };

	// The arrival area (the layout editor's name; despawn* is the original): each agent walking here picks its own random
	// spot in it (and despawns there after its last step), so a group spreads out instead of piling onto one point. In m.
	// The meta limits are the constants above (UHT can't read them)
	UPROPERTY(EditAnywhere, Category = "Waypoint", meta = (ClampMin = "0", ClampMax = "50"))
	float despawnLength{ DefaultArrivalAreaSize };
	UPROPERTY(EditAnywhere, Category = "Waypoint", meta = (ClampMin = "0", ClampMax = "50"))
	float despawnWidth{ DefaultArrivalAreaSize };

	// How close (m) an agent must get to its own spot in the area to have arrived
	UPROPERTY(EditAnywhere, Category = "Waypoint", meta = (ClampMin = "0.1", ClampMax = "5"))
	float arrivalTolerance{ DefaultArrivalTolerance };

	UPROPERTY(EditAnywhere, Category = "Waypoint")
	float sameFloorHeight{ 1.f };	// in meters

	// An agent that stops making progress this close (m) to its destination (the crowd there in the way) has arrived.
	// Keep it small: an agent stuck further out (an oncoming flow in the way) would count as arrived and go on to its
	// next step, which for the last one is despawning on the spot
	UPROPERTY(EditAnywhere, Category = "Waypoint", meta = (ClampMin = "0.2"))
	float crowdArrivalRadius{ 2.f };


protected:
	virtual void OnConstruction(const FTransform& Transform) override;

	// Called when the game starts or when spawned
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

public:
	// Called every frame
	virtual void Tick(float DeltaTime) override;

private:

	//Agents walk to it (and spawners start them on it): a Blueprint mesh on it (e.g. spawnerwaypointbp's Cube) must not cut a hole in the navmesh there.
	//Called from OnConstruction and BeginPlay: a packaged game doesn't rerun construction for actors placed in a level
	void StopMeshesAffectingNavigation();

	//Joins / leaves every set in WaypointSets under its registered name
	void JoinSets();
	void LeaveSets();

	//Kept apart from WaypointName so EndPlay deregisters the name it registered, even if WaypointName was edited since
	FString registeredName;

	//Tick's move tracking: where it settled (and its yaw), where it was last frame, and how long it has stood there
	FVector settledLocation{};
	double settledYaw{};
	FVector lastLocation{};
	double lastYaw{};
	float stillTime{};

};
