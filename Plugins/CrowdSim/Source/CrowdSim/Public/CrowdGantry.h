#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneZone.h"
#include "CrowdGantry.generated.h"

class UStaticMesh;
class UStaticMeshComponent;

/**
 * A ready-made fare gantry (layout editor types "Gantry" and "Gantry (accessible)"): a lane zone that lets one agent through
 * at a time (Max inside 1, one lane), between two cabinets. Agents queue at its mouth (FCrowdZoneGate, ST_Crowd's Queue);
 * the next one is let in once the one in it is past its paddles (GetPassDepth: PaddleDepth in from the end it went in by).
 * Its box is its passage, its scale its size in metres (X its length, Y the passage's width between the cabinets); placed
 * side by side, gantries make a bank (an agent queuing at one may go to a quicker one, UCrowdZoneSubsystem::ChooseOtherGate).
 *
 * The cabinets (CabinetMesh, any model, stretched; the engine's cube by default) stand just outside the passage and are
 * seen, not in the navmesh: in it, the navmesh would end the agent radius rounded up to its cells (57 cm) short of each,
 * closing a passage narrower than about 1.2 m. A hidden nav edge stands inside each cabinet, NavEdgeGapFor its passage
 * out from it (Crowd Lanes → Layout: at least MinNavPassage between the two, so even a narrow passage keeps a strip of
 * navmesh however it lines up with the navmesh's cells; bodies at most brush the cabinets). Placed side by
 * side, cabinet to cabinet; overlapping cabinets would put a neighbour's nav edge in the passage.
 *
 * Its flow is a setting like any lane zone's: the standard one one-way, the accessible one (wider) alternating, so either
 * way, one at a time.
 */
UCLASS()
class CROWDSIM_API ACrowdGantry : public ACrowdLaneZone {
	GENERATED_BODY()

public:
	// A 1.5 m long, 1 m wide passage, one way, one agent at a time
	ACrowdGantry();

	// Fits the cabinets after a move, turn or scale (then the lane zone's own tick)
	virtual void Tick(float DeltaSeconds) override;
	virtual void OnConstruction(const FTransform& Transform) override;

	// Its paddles' depth: the next agent is let in once the one in it is that far in
	virtual float GetPassDepth() const override { return PaddleDepth; }

	// Model of each cabinet, stretched to it (any size; a 1 m cube by default)
	UPROPERTY(EditAnywhere, Category = "Gantry")
	TObjectPtr<UStaticMesh> CabinetMesh;

	// Each cabinet's width (beside the passage), wide enough to hold its hidden nav edge inside it (NavEdgeGapFor: 35.5 cm
	// out for a 1 m passage; one beyond it would cut into the next passage of a bank), and its height
	UPROPERTY(EditAnywhere, Category = "Gantry", meta = (ClampMin = "1", Units = "Centimeters"))
	float CabinetWidth{ 45.f };

	UPROPERTY(EditAnywhere, Category = "Gantry", meta = (ClampMin = "1", Units = "Centimeters"))
	float CabinetHeight{ 100.f };

	// How far in from the end an agent goes in by its paddles are: past them, the next one is let in (at most half its
	// length, FCrowdZoneGate::Update)
	UPROPERTY(EditAnywhere, Category = "Gantry", meta = (ClampMin = "0", Units = "Centimeters"))
	float PaddleDepth{ 75.f };

protected:
	// Fits the cabinets before its lanes are first built (a level-placed one in a cooked build doesn't run OnConstruction)
	virtual void BeginPlay() override;

	// The cabinets either side of the passage, and the hidden nav edges inside them
	UPROPERTY(VisibleAnywhere, Category = "Gantry")
	TObjectPtr<UStaticMeshComponent> LeftCabinet;

	UPROPERTY(VisibleAnywhere, Category = "Gantry")
	TObjectPtr<UStaticMeshComponent> RightCabinet;

	UPROPERTY(VisibleAnywhere, Category = "Gantry")
	TObjectPtr<UStaticMeshComponent> LeftNavEdge;

	UPROPERTY(VisibleAnywhere, Category = "Gantry")
	TObjectPtr<UStaticMeshComponent> RightNavEdge;

private:
	// Puts the cabinets and nav edges either side of its passage, on its floor, as long as it is
	void UpdateParts();

	// The transform the parts were last fitted for
	FTransform PartsTransform;
};

/**
 * The accessible preset (layout editor type "Gantry (accessible)"): wider, for wheelchairs, prams and the elderly, and
 * alternating, so either way through, still one at a time; only its starting values differ
 */
UCLASS()
class CROWDSIM_API ACrowdAccessibleGantry : public ACrowdGantry {
	GENERATED_BODY()

public:
	// A 1.5 m wide passage, alternating
	ACrowdAccessibleGantry();

	// The one kind of gantry a disabled agent may go through
	virtual bool IsAccessible() const override { return true; }
};
