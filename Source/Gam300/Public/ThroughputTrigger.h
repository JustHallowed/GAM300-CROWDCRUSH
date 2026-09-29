// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Mass/EntityHandle.h"
#include "UObject/ObjectKey.h"
#include "ThroughputTrigger.generated.h"

class AThroughputTrigger;
class UArrowComponent;
class UBoxComponent;
class UPrimitiveComponent;
class UTextRenderComponent;
class UThroughputAgentProxyComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnThroughputAgentCrossed, AThroughputTrigger*, Trigger, bool, bIn);

/**
 * Counting plane for Mass agents. Place it anywhere, then move, rotate and scale it.
 *
 * The plane is a PlaneSize rectangle in the local YZ plane, centred on the actor. The arrow (local +X) is its
 * direction: walking through the plane along the arrow counts as in, against it as out.
 *
 * The plane is a real overlap trigger. Mass agents have no collision, so UThroughputAgentProxyProcessor gives
 * agents near a plane a proxy sphere at their feet (UThroughputAgentProxyComponent) that follows them. A crossing
 * is counted when a sphere stops overlapping the plane on the other side from where it started. The plane only
 * overlaps those spheres: it never blocks anything or affects the navmesh.
 *
 * The actor doesn't tick. Crossings are counted, broadcast and shown on the label only when they happen.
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

	UPROPERTY(EditAnywhere, Category = "Throughput")
	bool bShowLabel = true;

	// Shows the plane's outline and direction arrow in the game (e.g. while the layout is edited in the .exe).
	// In the editor they are always shown.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput")
	bool bShowPlaneInGame = false;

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

	// Resizes the plane at runtime. Width and height in cm, at least 10, multiplied by the actor scale.
	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void SetPlaneSize(FVector2D NewSize);

	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void SetShowPlaneInGame(bool bShow);

	// Triggers in World that have begun play
	static void GetTriggers(const UWorld* World, TArray<AThroughputTrigger*>& OutTriggers);

	// World-space bounds of the plane
	FBox GetPlaneBounds() const;

	virtual void OnConstruction(const FTransform& Transform) override;

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Called after a crossing has been counted. Override to react in C++, e.g. to signal the agent.
	virtual void HandleCrossing(FMassEntityHandle Entity, bool bIn) {}

	virtual FString GetLabelText() const;

private:
	friend class UThroughputAgentProxyProcessor;

	UFUNCTION()
	void OnPlaneBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	UFUNCTION()
	void OnPlaneEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex);

	// -1 behind the plane, +1 in front
	int8 GetSide(const UPrimitiveComponent& Proxy) const;

	// Called by UThroughputAgentProxyProcessor after it has moved the spheres: counts the crossings found by the
	// overlaps, fires the events and updates the label
	bool HasPendingCrossings() const { return !PendingCrossings.IsEmpty(); }
	void FlushCrossings();

	float ComputeRate(bool bCountIn, bool bCountOut) const;
	void UpdateLabel();

	// Applies PlaneSize to the trigger box and places the label to match
	void ApplyPlaneSize();

	void ApplyShowPlaneInGame();

	// The trigger. Its extent is set from PlaneSize, 2 cm thick.
	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UBoxComponent> Plane;

	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UArrowComponent> Direction;

	// Reads correctly from the +X side. Text renders double-sided, so it shows mirrored from -X.
	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UTextRenderComponent> Label;

	// Side each overlapping sphere came from
	TMap<TObjectKey<UPrimitiveComponent>, int8> EntrySides;
	// Crossings found by the overlaps, counted in FlushCrossings
	TArray<TPair<FMassEntityHandle, bool>> PendingCrossings;

	// Crossing times within the last RateWindow seconds, oldest first
	TArray<TPair<double, bool>> RecentCrossings;

	double StatsStartTime = 0.0;
	int32 InCount = 0;
	int32 OutCount = 0;

	static TArray<AThroughputTrigger*> ActiveTriggers;
};
