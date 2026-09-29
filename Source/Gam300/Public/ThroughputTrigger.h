// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Mass/EntityHandle.h"
#include "ThroughputTrigger.generated.h"

class AThroughputTrigger;
class UArrowComponent;
class UBoxComponent;
class UTextRenderComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnThroughputAgentCrossed, AThroughputTrigger*, Trigger, bool, bIn);

/**
 * Counting plane for Mass agents. Place it anywhere, then move, rotate and scale it.
 *
 * The plane is a PlaneSize rectangle in the local YZ plane, centred on the actor. The arrow (local +X) is its
 * direction: walking through the plane along the arrow counts as in, against it as out.
 *
 * Mass agents have no collision, so this doesn't use overlap events: UThroughputTriggerProcessor passes every
 * agent's position to every trigger each Mass frame, and a crossing is counted when an agent's step between two
 * frames goes through the rectangle. The plane has no collision and never blocks agents or affects the navmesh.
 */
UCLASS()
class GAM300_API AThroughputTrigger : public AActor
{
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	AThroughputTrigger();

	// Width (Y) and height (Z) of the plane in cm, multiplied by the actor scale
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput", meta = (ClampMin = "10"))
	FVector2D PlaneSize = FVector2D(400.f, 250.f);

	// Seconds of history used for the flow rates
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput", meta = (ClampMin = "1"))
	float RateWindow = 60.f;

	// An agent has to be this far in cm from the plane to be on a side. Stops an agent standing in the plane from
	// being counted over and over.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput", meta = (ClampMin = "0"))
	float SideTolerance = 10.f;

	// Moving further than this in cm between two frames is treated as a teleport and never counts
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput", meta = (ClampMin = "10"))
	float MaxStepDistance = 300.f;

	UPROPERTY(EditAnywhere, Category = "Throughput")
	bool bShowLabel = true;

	// An agent walked through the plane. bIn is true when it walked along the arrow.
	UPROPERTY(BlueprintAssignable, Category = "Throughput")
	FOnThroughputAgentCrossed OnAgentCrossed;

	// Crossings along the arrow
	UFUNCTION(BlueprintPure, Category = "Throughput")
	int32 GetInCount() const { return InCount; }

	// Crossings against the arrow
	UFUNCTION(BlueprintPure, Category = "Throughput")
	int32 GetOutCount() const { return OutCount; }

	UFUNCTION(BlueprintPure, Category = "Throughput")
	int32 GetTotalCount() const { return InCount + OutCount; }

	// In minus out
	UFUNCTION(BlueprintPure, Category = "Throughput")
	int32 GetNetCount() const { return InCount - OutCount; }

	// People per minute through the plane in both directions, averaged over the last RateWindow seconds
	UFUNCTION(BlueprintPure, Category = "Throughput")
	float GetFlowRate() const { return ComputeRate(true, true); }

	// People per minute along the arrow
	UFUNCTION(BlueprintPure, Category = "Throughput")
	float GetInFlowRate() const { return ComputeRate(true, false); }

	// People per minute against the arrow
	UFUNCTION(BlueprintPure, Category = "Throughput")
	float GetOutFlowRate() const { return ComputeRate(false, true); }

	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void ResetCounts();

	// Triggers in World that have begun play
	static void GetTriggers(const UWorld* World, TArray<AThroughputTrigger*>& OutTriggers);

	virtual void OnConstruction(const FTransform& Transform) override;

	// Called every frame
	virtual void Tick(float DeltaTime) override;

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Called after a crossing has been counted. Override to react in C++, e.g. to signal the agent.
	virtual void HandleCrossing(FMassEntityHandle Entity, bool bIn) {}

	virtual FString GetLabelText() const;

private:
	friend class UThroughputTriggerProcessor;

	struct FTrackedAgent
	{
		// -1 behind the plane, +1 in front, outside SideTolerance
		int8 Side = 0;
		// Position last update, in plane space
		FVector LastLocal = FVector::ZeroVector;
		uint32 SeenUpdate = 0;
	};

	// Called by UThroughputTriggerProcessor every Mass frame: BeginAgentUpdate, UpdateAgent for every agent,
	// then EndAgentUpdate, which counts the crossings and fires the events
	void BeginAgentUpdate();
	void UpdateAgent(FMassEntityHandle Entity, const FVector& Location);
	void EndAgentUpdate();

	float ComputeRate(bool bCountIn, bool bCountOut) const;
	void UpdateLabel();

	// Draws the plane in the editor. Its extent is set from PlaneSize, with no thickness.
	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UBoxComponent> Plane;

	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UArrowComponent> Direction;

	// Reads correctly from the +X side. Text renders double-sided, so it shows mirrored from -X.
	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UTextRenderComponent> Label;

	// Agents near the plane
	TMap<FMassEntityHandle, FTrackedAgent> TrackedAgents;
	// Crossings found during the current update, fired in EndAgentUpdate
	TArray<TPair<FMassEntityHandle, bool>> PendingCrossings;

	// Crossing times within the last RateWindow seconds, oldest first
	TArray<TPair<double, bool>> RecentCrossings;

	// Plane frame for the current update, without scale so local distances stay in cm
	FTransform UpdateFrame;
	double UpdateHalfWidth = 0.0;
	double UpdateHalfHeight = 0.0;
	// Region where agents are tracked, in world space
	FBox UpdateBounds;
	uint32 UpdateCount = 0;

	double StatsStartTime = 0.0;
	int32 InCount = 0;
	int32 OutCount = 0;
	float TimeSinceLabel = 0.f;

	static TArray<AThroughputTrigger*> ActiveTriggers;
};
