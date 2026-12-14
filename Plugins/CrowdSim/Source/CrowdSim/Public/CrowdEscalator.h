#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneZone.h"
#include "CrowdEscalator.generated.h"

class UStaticMesh;
class UStaticMeshComponent;

/**
 * A ready-made escalator (layout editor types "Escalator (2 lanes)" and "Escalator (1 lane)"): a one-way lane zone with a
 * belt, and the ramp it runs on. Its pivot is its foot (the middle of its bottom edge) and its scale its size in metres: X
 * its run (along its forward), Y its width, Z its rise. It climbs from its foot forward to its top; scaled (the gizmo
 * scales about the pivot), it grows from its foot, which stays where it stands, and the ramp, its sides and its lanes
 * follow (size and angle). The zone's box is the escalator's walkway, in front of and above the foot. Its walkway is never
 * narrower than its lanes need (GetMinWidth: its width is put back up to that).
 *
 * The ramp is a slab (StepMesh) under the diagonal, with a flat landing (LandingMesh, LandingLength) before its foot and
 * after its top, on which it's lined up with the floors (the top landing laid over the upper floor's edge, so the navmesh
 * joins). The slab and landings are real geometry, so the navmesh runs up the ramp, and not under it. A side wall
 * (SideMesh) stands just outside each edge of the walkway, left out of the navmesh: the navmesh ends about the agent radius
 * short of anything in it (57 cm), so walls in it cut the walkway's navmesh to a strip too narrow for its lanes. What keeps
 * agents off the ramp's sides (near the foot low enough to step on) is a hidden nav edge on each side, NavEdgeGap from the
 * walkway (Project Settings → Crowd Lanes → Layout) on a hidden deck level with the slab, so the navmesh ends just inside
 * the walls: wide enough for two agents side by side, bodies at most brushing the walls; seen, the slab is only
 * as wide as walkway and walls. With another escalator alongside nearer than that allows, halfway between the two walkways,
 * shared (GetNavEdgeGap: one escalator's edge in the other's reach would narrow it again). Its lanes run along the slab's
 * top from the foot up (bRunsDown: from the top down), and agents on them are carried at its belt speed
 * (UCrowdZoneAgentProcessor). Its flow is always one-way (IsFlowFixed).
 *
 * The meshes are stretched to the parts' sizes whatever their own size, so another model can be set (of the steps, of a
 * balustrade); the defaults are the engine's cube. The parts keep their own world transforms (a turned part under the
 * non-uniformly scaled root would shear): set whenever the escalator moves (UpdateParts).
 */
UCLASS()
class CROWDSIM_API ACrowdEscalator : public ACrowdLaneZone {
	GENERATED_BODY()

public:
	// An 8.5 m run rising 4.5 m (about 28 degrees), a 2 m walkway (and its side walls): one-way, two lanes, 0.5 m/s
	ACrowdEscalator();

	// Fits the ramp to its size after a move, turn or scale (then the lane zone's own tick: lanes rebuilt once it settles),
	// widening it first if it's narrower than its lanes need
	virtual void Tick(float DeltaSeconds) override;
	// Fits the ramp to its size (also in the editor); its flow stays one-way
	virtual void OnConstruction(const FTransform& Transform) override;

	// From its foot to its top along the slab's top (from the top down if it runs down), as wide as its walkway
	virtual void GetCorridor(TArray<FVector>& OutCentreLine, float& OutWidth) const override;

	// One-way, up or down (SetRunsDown): its flow isn't changed by SetSettings
	virtual bool IsFlowFixed() const override { return true; }

	// Its pivot is its foot, on the floor
	virtual double GetHalfHeight() const override { return 0.; }

	// Runs down instead of up: its lanes go from the top to the foot; rebuilt once it settles (layout editor, layouts)
	void SetRunsDown(bool bInRunsDown);

	// The narrowest its walkway can be (cm) for its lanes (at least one; UCrowdZoneSubsystem::MinWidthFor)
	float GetMinWidth() const;

	// Up (from its foot to its top) or down
	UPROPERTY(EditAnywhere, Category = "Escalator")
	bool bRunsDown{ false };

	// Model of the moving steps, stretched over the ramp (any size; a 1 m cube by default)
	UPROPERTY(EditAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMesh> StepMesh;

	// Model of each side (balustrade), stretched along the ramp
	UPROPERTY(EditAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMesh> SideMesh;

	// Model of each landing, stretched over it
	UPROPERTY(EditAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMesh> LandingMesh;

	// How thick the slab and landings are, how far each landing reaches beyond the ramp (0: none), how high the sides
	// stand above the steps, how thick they are
	UPROPERTY(EditAnywhere, Category = "Escalator", meta = (ClampMin = "1", Units = "Centimeters"))
	float SlabThickness{ 20.f };

	UPROPERTY(EditAnywhere, Category = "Escalator", meta = (ClampMin = "0", Units = "Centimeters"))
	float LandingLength{ 100.f };

	UPROPERTY(EditAnywhere, Category = "Escalator", meta = (ClampMin = "1", Units = "Centimeters"))
	float SideHeight{ 100.f };

	UPROPERTY(EditAnywhere, Category = "Escalator", meta = (ClampMin = "1", Units = "Centimeters"))
	float SideThickness{ 10.f };

protected:
	// Fits the ramp before its lanes are first built (a level-placed one in a cooked build doesn't run OnConstruction)
	virtual void BeginPlay() override;
	// Its slopes stop being a slope allow zone of the navmesh refinement
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	// Gives the escalators alongside their nav edges back (no longer halfway to this one)
	virtual void Destroyed() override;

	// Its root, at its foot, carrying its size (its scale)
	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<USceneComponent> Foot;

	// The ramp's slab, its landings and side walls
	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMeshComponent> Slab;

	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMeshComponent> BottomLanding;

	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMeshComponent> TopLanding;

	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMeshComponent> LeftSide;

	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMeshComponent> RightSide;

	// Hidden, in the navmesh only: out on the deck beyond each side wall, keeping agents off the ramp's sides
	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMeshComponent> LeftNavEdge;

	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMeshComponent> RightNavEdge;

	// Hidden, in the navmesh only: the walkable surface level with the slab, wider, out to the nav edges
	UPROPERTY(VisibleAnywhere, Category = "Escalator")
	TObjectPtr<UStaticMeshComponent> NavDeck;

	// On the ramp, at the end its lanes start from, pointing the way they go
	virtual void UpdateArrow() override;

private:
	// Its size (cm, never negative: a mirrored scale doesn't turn it inside out)
	FVector GetSize() const;

	// The middles of the ramp's bottom (its foot) and top edges, on the slab's top
	void GetRampEnds(FVector& OutBottom, FVector& OutTop) const;

	// Puts the slab, landings, side walls and nav edges on its diagonal, sized to it, and the arrow on the ramp; then (unless
	// bNeighboursToo is false) refits the escalators whose nav edges that moves
	void UpdateParts(bool bNeighboursToo = true);

	// How far out from its walkway's edge (cm; its right side, or its left) its nav edge stands: NavEdgeGap, or
	// halfway to the walkway of another escalator alongside on that side (parallel within 1 degree, beside its run, at about
	// its height there) if nearer, but never inside its own wall
	double GetNavEdgeGap(bool bRight) const;

	// Refits it if its nav edges' gaps changed (another escalator moved, came or went)
	void RefitIfEdgesMoved();

	// Each other escalator (not one being destroyed) refitted if its nav edges' gaps changed
	void RefitNeighbours();

	// Widens it to GetMinWidth if it's narrower (keeping the sign of a mirrored scale)
	void KeepMinWidth();

	// The transform the parts were last fitted for, and the nav edges' gaps (-1: not fitted yet)
	FTransform PartsTransform;
	double LeftEdgeGap{ -1. };
	double RightEdgeGap{ -1. };
};

/**
 * The single-lane preset (layout editor type "Escalator (1 lane)"): only its starting values differ (one lane, about as
 * narrow as that allows); its lane count stays editable like any escalator's
 */
UCLASS()
class CROWDSIM_API ACrowdSingleLaneEscalator : public ACrowdEscalator {
	GENERATED_BODY()

public:
	// One lane, 1.3 m wide
	ACrowdSingleLaneEscalator();
};
