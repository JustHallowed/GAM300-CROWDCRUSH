#pragma once

#include "CoreMinimal.h"
#include "CrowdLiftSubsystem.h"
#include "GameFramework/Actor.h"
#include "CrowdLiftActor.generated.h"

class UArrowComponent;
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
 */
UCLASS()
class CROWDSIM_API ACrowdLift : public AActor {
	GENERATED_BODY()

public:
	// Two stops 4.5 m apart, 1 m/s, a 2 m by 2 m cabin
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

	// How many floors it serves and how far apart (m), clamped to the limits; its parts and links are made again
	void SetStops(int32 InStopCount, float InSpacingMetres);
	void SetSpeed(float InMetresPerSecond);

	// How many people its cabin holds: its floor area times Crowd Lanes → Lift's people per square metre (at least one)
	int32 GetCapacity() const;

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
	float SpeedMetresPerSecond{ 1.f };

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

	// The links are out of date, and for how long (s) the lift has stood still since
	bool bLinksDirty{ false };
	float LinksStillSeconds{ 0.f };

	// The transform and settings the parts were last fitted for
	FTransform PartsTransform;
	int32 PartsStopCount{ 0 };
	float PartsSpacing{ 0.f };

	// Its lift in UCrowdLiftSubsystem, and the setup it was last given
	int32 LiftId{ INDEX_NONE };
	FCrowdLiftSetup PushedSetup;
};
