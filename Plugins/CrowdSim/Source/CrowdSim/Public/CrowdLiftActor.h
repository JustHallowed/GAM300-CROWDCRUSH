#pragma once

#include "CoreMinimal.h"
#include "CrowdLiftSubsystem.h"
#include "GameFramework/Actor.h"
#include "CrowdLiftActor.generated.h"

class UArrowComponent;
class UMaterialInstanceDynamic;
class UNavLinkComponent;
class UStaticMesh;
class UStaticMeshComponent;

/**
 * A lift (layout editor type "Lift"): one cabin that goes between floors. Its pivot is on the lowest floor at the middle of the shaft and
 * its scale X and Y (metres) are the cabin's length (its door is on the +X end) and width; Z is ignored (the cabin is as high as Crowd
 * Lanes → Lift says). Stops: StopCount floors StopSpacingMetres apart, the first at its pivot.
 *
 * What it builds: a cabin (seen, moved to where the cabin is each frame), in front of its door at each stop a lobby, and between every
 * two lobbies a navmesh link, so an agent's one path search sees the lift as an edge (a vertical one: the lobbies are one above another,
 * so the link is no sideways length at all). The lobby at a stop above the first is a pad of floor the lift builds (no navmesh under-fill, so
 * it can stand over the floor below); the first stop's is the floor it stands on. The cabin itself is not in the navmesh. It is accessible
 * to everyone (a disabled agent's way between floors). The cabin's state is UCrowdLiftSubsystem's (CrowdLift::FCabin); this object only
 * places things, keeps the subsystem told of its setup and moves the cabin mesh.
 *
 * Like the escalator's, its parts keep their own world transforms (the root carries the scale the layout editor sets).
 *
 * The model is built to be known at a glance as a lift: an open cabin (floor, ceiling and its light, a back wall, corner posts and rails) whose doors
 * slide open and shut with the cabin's own phases; at every stop a door frame with landing doors that open when the cabin is there and shut when it
 * is not, an indicator above them with an up and a down arrow lit for the way the cabin goes, a call panel whose button lights while the lift is
 * called, and a bright sill; four posts for the shaft. Visual only (no collision, nothing in the navmesh). CrowdLiftModel has the door rules.
 */
UCLASS()
class CROWDSIM_API ACrowdLift : public AActor {
	GENERATED_BODY()

public:
	// Two stops 4.5 m apart, 1.5 m/s, a 2 m by 2 m cabin
	ACrowdLift();

	// Fits its parts after a move, turn or scale, tells the subsystem of any change, and moves the cabin to where it is
	virtual void Tick(float DeltaSeconds) override;
	virtual void OnConstruction(const FTransform& Transform) override;

	// The limits of the settings (the UPROPERTY meta below repeats them: it can only take literals)
	static constexpr int32 MinStops{ 2 };
	static constexpr int32 MaxStops{ 8 };
	static constexpr float MinSpacingMetres{ 1.f };
	static constexpr float MaxSpacingMetres{ 12.f };
	static constexpr float MinSpeedMetresPerSecond{ 0.2f };
	static constexpr float MaxSpeedMetresPerSecond{ 5.f };

	// The number of parts of the cabin's model, of a stop's, and of the shaft's
	static constexpr int32 CabinPartCount{ 13 };
	static constexpr int32 StopPartCount{ 11 };
	static constexpr int32 ShaftPostCount{ 4 };

	// How many floors it serves and how far apart (m), clamped to the limits; its parts and links are made again
	void SetStops(int32 InStopCount, float InSpacingMetres);
	void SetSpeed(float InMetresPerSecond);

	// Which stops open at the back: a bit for each (0 = the front, the actor's +X, for all). A lift with doors at both ends takes people in on one side at one
	// floor and out on the other side at another, so a floor's lobby can face open ground instead of the wall of the one above
	UPROPERTY(EditAnywhere, Category = "Lift", meta = (ClampMin = "0"))
	int32 RearDoorStops{ 0 };

	void SetRearDoorStops(int32 Mask);
	void SetRearDoor(int32 Stop, bool bRear);
	bool HasRearDoor(int32 Stop) const { return Stop >= 0 && ((RearDoorStops >> FMath::Min(Stop, 30)) & 1) != 0; }

	// How many people its cabin holds: its floor area times Crowd Lanes → Lift's people per square metre (at least one)
	int32 GetCapacity() const;

	// The left door of the cabin and of a stop's landing (what slides open: the tests watch them); null if there is none
	const UStaticMeshComponent* GetCabinDoor() const;
	const UStaticMeshComponent* GetLandingDoor(int32 Stop) const;

	// Its id in UCrowdLiftSubsystem (INDEX_NONE until it has begun play)
	int32 GetLiftId() const { return LiftId; }

	// Where the lobby is at a stop (on the floor in front of the door) and the cabin's floor there (world, cm)
	FVector GetLobbyLocation(int32 Stop) const;
	FVector GetStopFloor(int32 Stop) const;

	// Built for everyone, a disabled agent included: what a lift is to the cost model and to who may use it. Nothing reads it yet (agents
	// don't choose a lift by cost until its link is costed), as ACrowdLaneZone::IsAccessible is read for the zones
	bool IsAccessible() const { return true; }

	// How many floors it serves
	UPROPERTY(EditAnywhere, Category = "Lift", meta = (ClampMin = "2", ClampMax = "8"))
	int32 StopCount{ 2 };

	// How far apart its floors are (m)
	UPROPERTY(EditAnywhere, Category = "Lift", meta = (ClampMin = "1.0", ClampMax = "12.0", Units = "Meters"))
	float StopSpacingMetres{ 4.5f };

	// How fast the cabin travels between floors (m/s)
	UPROPERTY(EditAnywhere, Category = "Lift", meta = (ClampMin = "0.2", ClampMax = "5.0", Units = "MetersPerSecond"))
	float SpeedMetresPerSecond{ 1.5f };

	// Model of the cabin and of the lobby pads, stretched to their sizes (any size; a 1 m cube by default)
	UPROPERTY(EditAnywhere, Category = "Lift")
	TObjectPtr<UStaticMesh> PartMesh;

protected:
	// Fits its parts, makes its lift in UCrowdLiftSubsystem and its links
	virtual void BeginPlay() override;
	// Takes its lift out of the subsystem and its link actors away
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Its root, carrying its size (its scale)
	UPROPERTY(VisibleAnywhere, Category = "Lift")
	TObjectPtr<USceneComponent> Foot;

	// The parts of the cabin's model (made with the object) and of the stops' landings and the shaft (made as the stops change). The cabin's pick volume
	// below stays: it is what the layout editor clicks, and stands where the cabin is, drawn or not
	UPROPERTY(VisibleAnywhere, Category = "Lift")
	TArray<TObjectPtr<UStaticMeshComponent>> CabinModel;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> StopModel;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> ShaftModel;

	// The shaft's footprint at every stop (a box the size of the cabin and as high): hidden, blocking only Pawn, which is what takes it out of the
	// navmesh, so nobody walks through the cabin's walls where the cabin is not (it is not in the navmesh itself: it moves)
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> ShaftBlocks;

	// Each stop's up arrow, down arrow and call button, to light them
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> StopLights;

	// The mesh of the arrows (a cone)
	UPROPERTY()
	TObjectPtr<UStaticMesh> ConeMesh;

	// The cabin (clickable in the layout editor, not in the navmesh) and the arrow at its door
	UPROPERTY(VisibleAnywhere, Category = "Lift")
	TObjectPtr<UStaticMeshComponent> Cabin;

	UPROPERTY(VisibleAnywhere, Category = "Lift")
	TObjectPtr<UArrowComponent> DoorArrow;

private:
	// The navmesh links between the lobbies: for each pair of stops a small inert actor of its own, standing at the lower lobby with a link
	// component whose link starts at its origin. (A link component on the lift itself was not taken by the navigation system, one on an
	// actor of its own is, so this is how they are made.) Made once play has begun, and again once the lift has stood still after a
	// change (making them is the costly part: dragging a lift must not remake them every frame); destroyed with it
	UPROPERTY(Transient)
	TArray<TObjectPtr<AActor>> LinkHosts;

	// The pad of floor at each stop above the first
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> Pads;

	// Takes the link actors away
	void DestroyLinks();

	// The lobby at every stop (GetLobbyLocation for each)
	TArray<FVector> GetLobbies() const;

	// Its cabin's length and width (cm) from its scale, never under half a metre
	FVector2D GetCabinSize() const;

	// The setup the subsystem is given, from the settings and where it stands
	FCrowdLiftSetup MakeSetup() const;

	// Puts the pads, the links and the cabin where they go; tells the subsystem if the setup changed
	void UpdateParts();

	// Makes the navmesh links between the lobbies (again, if they moved or changed)
	void UpdateLinks();

	// Moves the cabin mesh to the height the subsystem has it at
	void PlaceCabin();

	// Where the cabin's floor is (world, cm): the subsystem's cabin once it has begun play, the first stop's until then
	double GetCabinFloorZ() const;

	// Makes or takes away the stops' parts and the shaft's posts for the number of stops
	void BuildStopModel();

	// Puts every part of the model where it goes (after a move, a turn, a resize or a change of stops)
	void FitModel();

	// The parts that move with the cabin: its body, the doors, the arrows and the call buttons follow the cabin's state (only what changed)
	void AnimateModel();

	// What the model was last drawn for: the cabin's floor, how open its doors are and at which stop, its direction and the stops called
	double ModelFloor{ -1e9 };
	float ModelDoors{ -1.f };
	int32 ModelStop{ -1 };
	int32 ModelDirection{ -2 };
	uint32 ModelCalls{ ~0u };
	bool bModelTinted{ false };

	// The links are out of date, and for how long (s) the lift has stood still since
	bool bLinksDirty{ false };
	float LinksStillSeconds{ 0.f };

	// The transform and settings the parts were last fitted for
	FTransform PartsTransform;
	int32 PartsStopCount{ 0 };
	int32 PartsRearDoors{ 0 };
	float PartsSpacing{ 0.f };

	// Its lift in UCrowdLiftSubsystem, and the setup it was last given
	int32 LiftId{ INDEX_NONE };
	FCrowdLiftSetup PushedSetup;
};
