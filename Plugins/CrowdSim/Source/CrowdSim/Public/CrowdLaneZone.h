#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BaseWaypoint.h"
#include "CrowdZoneTypes.h"
#include "CrowdLaneZone.generated.h"

class UArrowComponent;
class UBoxComponent;
class UMaterialInterface;

/**
 * A corridor where agents walk in lanes instead of on the navmesh (hybrid navigation, Docs/MassCrowd.md): a box whose
 * length is along its forward (X) axis and width across it, made into ZoneGraph lanes by UCrowdZoneSubsystem. Agents
 * whose route runs along it join a lane going their way and leave it at the other end.
 *
 * Flow: two-way (keep left), one-way along its arrow, or alternating (one way at a time, like a gantry). An escalator or
 * travelator is a zone with a belt speed, tilted to lie on the ramp for an escalator: its lanes follow the tilt, and agents
 * in it are carried along at that speed.
 *
 * Placed by hand (layout editor type "Lane Zone"; scale X and Y in metres set its size), or as a ready-made object that is
 * one (ACrowdEscalator). Moved, turned, scaled or reconfigured, its lanes are rebuilt once it has stood still for
 * SettleTime, like a waypoint. Doesn't affect the navmesh or collide.
 */
UCLASS()
class CROWDSIM_API ACrowdLaneZone : public AActor {
	GENERATED_BODY()

public:
	// A 10 m by 3 m box drawn as lines (no collision, no navmesh effect) and the flow arrow; ticks while paused
	ACrowdLaneZone();

	// Turns the arrow with an alternating zone's lanes, and rebuilds the zone's lanes once it has stood still for SettleTime
	// after being moved or edited
	virtual void Tick(float DeltaSeconds) override;
	// Places the arrow (also in the editor)
	virtual void OnConstruction(const FTransform& Transform) override;

	// Seconds it must stand still after a change before its lanes are rebuilt (the same as a waypoint)
	static constexpr float SettleTime{ ABaseWaypoint::SettleTime };

	// Its corridor: the centre line along it at its floor (from its back to the way its arrow points, tilted with it), and
	// its width (cm, wall to wall: the lanes keep the navmesh agent radius off each side, UCrowdZoneSubsystem::LaneCounts).
	// A subclass shaped otherwise (an escalator's diagonal) gives its own
	virtual void GetCorridor(TArray<FVector>& OutCentreLine, float& OutWidth) const;

	// The settings' limits (the UPROPERTY meta below repeats them, as meta can't name a constant)
	static constexpr float MaxBeltSpeedLimit{ 5.f };	// m/s
	static constexpr float MinHoldLimit{ 1.f };	// s
	static constexpr float MaxHoldLimit{ 120.f };	// s
	static constexpr int32 MaxLaneCountLimit{ 12 };
	static constexpr int32 MaxAgentsInsideLimit{ 100 };

	// Its settings as the zone subsystem takes them (belt speed in cm/s)
	FCrowdZoneSettings GetSettings() const;

	// Changes its flow (not if IsFlowFixed), whether nobody may go against it, belt speed and alternating hold, clamped to
	// the limits above; its lanes are rebuilt (layout editor, layouts). Its lane count: SetLaneCount
	void SetSettings(ECrowdLaneFlow InFlow, bool bInFlowMandatory, float InBeltMetresPerSecond, float InMaxHoldSeconds);

	// Changes how many lanes it has (0: as many as fit its width), clamped to MaxLaneCountLimit; its lanes are rebuilt
	void SetLaneCount(int32 InLaneCount);

	// Changes how many agents may be in it at a time (0: no limit), clamped to MaxAgentsInsideLimit
	void SetMaxAgentsInside(int32 InMaxAgentsInside);

	// How many lanes it gets: LaneCount, or as many as fit its width (when it's 0, or it's more than fit)
	int32 GetEffectiveLaneCount() const;

	// The settings its lanes were last built with (differ from GetSettings until a change settles and it rebuilds)
	const FCrowdZoneSettings& GetBuiltSettings() const { return BuiltSettings; }

	// How deep (cm) an agent let in (with a Max inside) goes before the next one is let in: Crowd Lanes' DefaultPassDepth.
	// A subclass that knows its own (a gantry: its paddles) gives that
	virtual float GetPassDepth() const;

	// Whether it is built for everyone, a disabled agent too (the accessible gantry, the lift); a standard gantry and an escalator
	// are not. FCrowdZoneSettings::bAccessible
	virtual bool IsAccessible() const { return false; }

	// Whether its flow is part of what it is (an escalator: one-way), not a setting: SetSettings leaves it, and the layout
	// editor doesn't offer it (nor turning the zone round to flip it)
	virtual bool IsFlowFixed() const { return false; }

	// Lets clicks (Visibility traces) hit it, for the layout editor; off by default, so nothing else hits it
	void SetClickable(bool bClickable);

	// The box marking out the zone (the only thing of a plain zone clicks hit)
	UBoxComponent* GetBox() const { return Box; }

	// Its zone in UCrowdZoneSubsystem (INDEX_NONE until it has one)
	int32 GetZoneId() const { return ZoneId; }

	// How far above the floor its pivot is (the middle of the box; a subclass with its pivot elsewhere says so). Right on the
	// class default object too, which the layout editor asks before placing one: it reads the box's relative scale, not its
	// world scale (not set up on the CDO)
	virtual double GetHalfHeight() const;

	// Which ways its lanes go
	UPROPERTY(EditAnywhere, Category = "Lane Zone")
	ECrowdLaneFlow Flow{ ECrowdLaneFlow::TwoWay };

	// How many lanes (lines of traffic): 0 as many as fit its width; more, that many sharing its width
	UPROPERTY(EditAnywhere, Category = "Lane Zone", meta = (ClampMin = "0", ClampMax = "12"))
	int32 LaneCount{ 0 };

	// One-way or alternating: nobody goes against its flow (a gantry). Off: agents whose personality lets them (Defiance)
	// may walk against it rather than go a long way round or wait (a corridor, an escalator someone runs up)
	UPROPERTY(EditAnywhere, Category = "Lane Zone", meta = (EditCondition = "Flow != ECrowdLaneFlow::TwoWay"))
	bool bFlowMandatory{ true };

	// Escalator or travelator: agents in it are carried along the lane they're on at this speed on top of their walking
	// (against it, slowed by as much). 0: an ordinary corridor. m/s
	UPROPERTY(EditAnywhere, Category = "Lane Zone", meta = (ClampMin = "0.0", ClampMax = "5.0", Units = "MetersPerSecond"))
	float BeltSpeed{ 0.f };

	// Alternating only: how long it keeps letting agents in its current way once others are waiting for the other way
	UPROPERTY(EditAnywhere, Category = "Lane Zone", meta = (ClampMin = "1.0", ClampMax = "120.0", Units = "Seconds", EditCondition = "Flow == ECrowdLaneFlow::Alternating"))
	float MaxHoldSeconds{ 10.f };

	// How many agents may be in it at a time (a gantry: 1); the others wait at its mouth. 0: no limit
	UPROPERTY(EditAnywhere, Category = "Lane Zone", meta = (ClampMin = "0", ClampMax = "100"))
	int32 MaxAgentsInside{ 0 };

	// Material on the parts it is built of, if it has any (an escalator's slab, landings and sides, a gantry's cabinets);
	// none: the parts' meshes keep their own. The layout editor sets it on the ones it places (Project Settings -> Game ->
	// Layout Objects)
	UPROPERTY(EditAnywhere, Category = "Lane Zone")
	TObjectPtr<UMaterialInterface> PartsMaterial;

protected:
	// Makes its zone in UCrowdZoneSubsystem
	virtual void BeginPlay() override;
	// Removes its zone
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Its extent: 1 m across before scaling (extent 50 cm), so its scale in metres is its size; drawn as lines
	UPROPERTY(VisibleAnywhere, Category = "Lane Zone")
	TObjectPtr<UBoxComponent> Box;

	// The way its lanes go (one-way: its forward; alternating: the way it goes now), on its floor
	UPROPERTY(VisibleAnywhere, Category = "Lane Zone")
	TObjectPtr<UArrowComponent> Arrow;

	// Shows the arrow for one-way and alternating zones, at its floor, the way its lanes go now (a subclass with its own
	// corridor places it on that)
	virtual void UpdateArrow();

	// Its corridor changed in a way its transform and settings don't show (an escalator turned to run down): its lanes are
	// rebuilt once it has settled
	void MarkCorridorChanged();

private:
	// Gives UCrowdZoneSubsystem its corridor as it is now: makes its zone if it has none yet, otherwise updates it
	void SubmitCorridor();

	// Its zone in UCrowdZoneSubsystem
	int32 ZoneId{ INDEX_NONE };

	// MarkCorridorChanged was called since its lanes were last built
	bool bCorridorChanged{ false };

	// The way the arrow shows its lanes going: +1 along its forward, -1 against (an alternating zone turned)
	int32 ShownDirection{ 1 };

	// The transform and settings its lanes were last built for, and how long it has stood still since it last changed
	FTransform BuiltTransform;
	FTransform LastTransform;
	FCrowdZoneSettings BuiltSettings;
	float StillTime{};
};
