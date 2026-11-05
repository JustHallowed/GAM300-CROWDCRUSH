#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BaseWaypoint.h"
#include "CrowdZoneTypes.h"
#include "CrowdLaneZone.generated.h"

class UArrowComponent;
class UBoxComponent;

/**
 * A corridor where agents walk in lanes instead of on the navmesh (hybrid navigation, Docs/MassCrowd.md): a box whose
 * length is along its forward (X) axis and width across it, made into ZoneGraph lanes by UCrowdZoneSubsystem. Agents
 * whose route runs along it join a lane going their way and leave it at the other end.
 *
 * Flow: two-way (keep left), one-way along its arrow, or alternating (one way at a time, like a gantry). An escalator or
 * travelator is a zone with a belt speed, tilted to lie on the ramp for an escalator: its lanes follow the tilt, and agents
 * in it are carried along at that speed.
 *
 * Placed by hand for now (layout editor type "Lane Zone"; scale X and Y in metres set its size). Moved, turned, scaled or
 * reconfigured, its lanes are rebuilt once it has stood still for SettleTime, like a waypoint. Doesn't affect the navmesh
 * or collide.
 */
UCLASS()
class CROWDSIM_API ACrowdLaneZone : public AActor {
	GENERATED_BODY()

public:
	ACrowdLaneZone();

	virtual void Tick(float DeltaSeconds) override;
	virtual void OnConstruction(const FTransform& Transform) override;

	// Seconds it must stand still after a change before its lanes are rebuilt (the same as a waypoint)
	static constexpr float SettleTime{ ABaseWaypoint::SettleTime };

	// Its corridor: the centre line along it at its floor (from its back to the way its arrow points, tilted with it), and
	// its width (cm, wall to wall: the lanes keep the navmesh agent radius off each side, UCrowdZoneSubsystem::LaneCounts)
	void GetCorridor(TArray<FVector>& OutCentreLine, float& OutWidth) const;

	// The settings' limits (the UPROPERTY meta below repeats them, as meta can't name a constant)
	static constexpr float MaxBeltSpeedLimit{ 5.f };	// m/s
	static constexpr float MinHoldLimit{ 1.f };	// s
	static constexpr float MaxHoldLimit{ 120.f };	// s

	// Its settings as the zone subsystem takes them (belt speed in cm/s)
	FCrowdZoneSettings GetSettings() const;

	// Changes its flow, belt speed and alternating hold, clamped to the limits above; its lanes are rebuilt (layout editor,
	// layouts)
	void SetSettings(ECrowdLaneFlow InFlow, float InBeltMetresPerSecond, float InMaxHoldSeconds);

	// Lets clicks (Visibility traces) hit it, for the layout editor; off by default, so nothing else hits it
	void SetClickable(bool bClickable);

	// How far above the floor its pivot is (the middle of the box). Right on the class default object too, which the layout
	// editor asks before placing one: it reads the box's relative scale, not its world scale (not set up on the CDO)
	double GetHalfHeight() const;

	// Which ways its lanes go
	UPROPERTY(EditAnywhere, Category = "Lane Zone")
	ECrowdLaneFlow Flow{ ECrowdLaneFlow::TwoWay };

	// Escalator or travelator: agents in it are carried along its flow at this speed on top of their walking (along the way
	// each walks, in a two-way zone). 0: an ordinary corridor. m/s
	UPROPERTY(EditAnywhere, Category = "Lane Zone", meta = (ClampMin = "0.0", ClampMax = "5.0", Units = "MetersPerSecond"))
	float BeltSpeed{ 0.f };

	// Alternating only: how long it keeps letting agents in its current way once others are waiting for the other way
	UPROPERTY(EditAnywhere, Category = "Lane Zone", meta = (ClampMin = "1.0", ClampMax = "120.0", Units = "Seconds", EditCondition = "Flow == ECrowdLaneFlow::Alternating"))
	float MaxHoldSeconds{ 10.f };

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Its extent: 1 m across before scaling (extent 50 cm), so its scale in metres is its size; drawn as lines
	UPROPERTY(VisibleAnywhere, Category = "Lane Zone")
	TObjectPtr<UBoxComponent> Box;

	// Its forward (one-way: the way its lanes go), on its floor
	UPROPERTY(VisibleAnywhere, Category = "Lane Zone")
	TObjectPtr<UArrowComponent> Arrow;

private:
	// Gives UCrowdZoneSubsystem its corridor as it is now: makes its zone if it has none yet, otherwise updates it
	void SubmitCorridor();

	// Shows the arrow for one-way and alternating zones, at its floor
	void UpdateArrow();

	// Its zone in UCrowdZoneSubsystem
	int32 ZoneId{ INDEX_NONE };

	// The transform and settings its lanes were last built for, and how long it has stood still since it last changed
	FTransform BuiltTransform;
	FTransform LastTransform;
	FCrowdZoneSettings BuiltSettings;
	float StillTime{};
};
