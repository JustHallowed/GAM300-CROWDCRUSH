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
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPrimitiveComponent;
class UStaticMeshComponent;
class UTextRenderComponent;
class UThroughputAgentProxyComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnThroughputAgentCrossed, AThroughputTrigger*, Trigger);

/**
 * One-way counting plane for Mass agents. Place it anywhere, then move, rotate and scale it.
 *
 * The plane is a PlaneSize rectangle in the local YZ plane, centred on the actor. The arrow (local +X) points into
 * the plane from the side agents come from: only agents walking through the plane along the arrow are counted. To
 * count both directions of one opening, place a second plane next to it with the arrow reversed.
 *
 * The plane is a real overlap trigger. Mass agents have no collision, so UThroughputAgentProxyProcessor gives
 * agents near a plane a proxy sphere at their feet (UThroughputAgentProxyComponent) that follows them. A crossing
 * is counted when a sphere starts overlapping the plane from the arrow's side and stops overlapping it on the other
 * side. The plane only overlaps those spheres: it never blocks anything or affects the navmesh.
 *
 * The actor doesn't tick. Crossings are counted, broadcast and shown on the label only when they happen.
 */
UCLASS()
class CROWDANALYTICS_API AThroughputTrigger : public AActor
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

	// Fills the plane with a see-through colour so the gate is visible in the game (and the editor)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput")
	bool bShowTint = true;

	// Colour of the plane's tint. Alpha is the opacity: 0 invisible, 1 solid.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput")
	FLinearColor TintColor = FLinearColor(0.3f, 0.7f, 1.f, 0.15f);

	// Shows an arrow on the floor across the bottom of the plane, pointing in the counted direction
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput")
	bool bShowFloorArrow = true;

	// Colour of the floor arrow. Alpha is the opacity.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throughput")
	FLinearColor FloorArrowColor = FLinearColor(0.3f, 0.7f, 1.f, 0.6f);

	// An agent walked through the plane along the arrow
	UPROPERTY(BlueprintAssignable, Category = "Throughput")
	FOnThroughputAgentCrossed OnAgentCrossed;

	// Crossings along the arrow
	UFUNCTION(BlueprintPure, Category = "Throughput")
	int32 GetCount() const { return Count; }

	// People per minute along the arrow, averaged over the last RateWindow seconds
	UFUNCTION(BlueprintPure, Category = "Throughput")
	float GetFlowRate() const;

	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void ResetCounts();

	// Crowd replay: the counts as they were at a past moment. CrossingTimes: world times of the crossings within the
	// last RateWindow, oldest first; StatsStart: world time counting started (for the flow rate's window). Crossings in
	// progress are dropped.
	void RestoreCounts(int32 NewCount, TConstArrayView<double> CrossingTimes, double StatsStart);

	// Resizes the plane at runtime. Width and height in cm, at least 10, multiplied by the actor scale.
	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void SetPlaneSize(FVector2D NewSize);

	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void SetShowPlaneInGame(bool bShow);

	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void SetShowTint(bool bShow);

	// Alpha is the opacity
	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void SetTintColor(FLinearColor NewColor);

	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void SetShowFloorArrow(bool bShow);

	// Lets mouse clicks (Visibility traces) hit the plane, so the runtime layout editor can select it in the world.
	// Off by default: clicks and traces go through the plane.
	UFUNCTION(BlueprintCallable, Category = "Throughput")
	void SetClickable(bool bClickable);

	// Triggers in World that have begun play
	static void GetTriggers(const UWorld* World, TArray<AThroughputTrigger*>& OutTriggers);

	// World-space bounds of the plane
	FBox GetPlaneBounds() const;

	// How far the actor's pivot is above the plane's bottom edge, in cm, before the actor's scale (the plane is centred on the actor)
	double GetPlaneHalfHeight() const { return 0.5 * PlaneSize.Y; }

	// True if the plane's bottom edge is far enough above the navmesh under it that it may miss agents (their proxy
	// spheres only reach about 80 cm above their feet), e.g. after its height was scaled down about its centre.
	// False if there is no navmesh near it. Projects onto the navmesh, so call it for a few gates, not every agent.
	bool HasGapUnderneath() const;

	virtual void OnConstruction(const FTransform& Transform) override;

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Called after a crossing has been counted. Override to react in C++, e.g. to signal the agent.
	virtual void HandleCrossing(FMassEntityHandle Entity) {}

	virtual FString GetLabelText() const;

private:
	friend class UThroughputAgentProxyProcessor;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FThroughputTriggerTestAccess;
#endif

	UFUNCTION()
	void OnPlaneBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	UFUNCTION()
	void OnPlaneEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex);

	// -1 on the arrow's side of the plane, +1 on the other side
	int8 GetSide(const UPrimitiveComponent& Proxy) const;

	// Called by UThroughputAgentProxyProcessor after it has moved the spheres: counts the crossings found by the
	// overlaps, fires the events and updates the label
	bool HasPendingCrossings() const { return !PendingCrossings.IsEmpty(); }
	void FlushCrossings();

	void UpdateLabel();

	// Applies PlaneSize to the trigger box and places the label to match
	void ApplyPlaneSize();

	// Called whenever the plane is moved, rotated or scaled while playing (e.g. by the layout editor's gizmo):
	// - drops crossings in progress, since the plane sweeping over standing agents isn't them walking through it;
	// - on a scale change, re-applies the plane size so the label and floor arrow stay at the plane's edges.
	void OnPlaneTransformUpdated(USceneComponent* Component, EUpdateTransformFlags Flags, ETeleportType Teleport);

	// The plane's world scale, made positive and never zero (ApplyPlaneSize divides by it)
	FVector GetSafePlaneScale() const;

	void ApplyShowPlaneInGame();

	// Applies bShowTint and TintColor to the tint panel
	void ApplyTint();

	// Applies bShowFloorArrow and FloorArrowColor to the floor arrow
	void ApplyFloorArrow();

	// The trigger. Its extent is set from PlaneSize, 2 cm thick.
	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UBoxComponent> Plane;

	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UArrowComponent> Direction;

	// See-through panel filling the plane (engine Plane mesh with M_ThroughputTint). No collision.
	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UStaticMeshComponent> Tint;

	// Hard reference so the material is always packaged with the game
	UPROPERTY()
	TObjectPtr<UMaterialInterface> TintMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> TintMID;

	// Floor arrow: a flat shaft and a flattened cone (engine basic shapes, M_ThroughputTint), lying on the floor at
	// the bottom of the plane. Parented to FloorArrow, which ignores the actor's scale so the arrow keeps its size.
	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<USceneComponent> FloorArrow;

	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UStaticMeshComponent> FloorArrowShaft;

	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UStaticMeshComponent> FloorArrowHead;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> FloorArrowMID;

	// Reads correctly from the arrow's side (-X). Text renders double-sided, so it shows mirrored from +X.
	UPROPERTY(VisibleAnywhere, Category = "Throughput")
	TObjectPtr<UTextRenderComponent> Label;

	// Overlapping spheres that came from the arrow's side. Spheres from the other side are never counted.
	TSet<TObjectKey<UPrimitiveComponent>> EnteredFromBehind;
	// Agents that crossed, counted in FlushCrossings
	TArray<FMassEntityHandle> PendingCrossings;

	// Crossing times within the last RateWindow seconds, oldest first
	TArray<double> RecentCrossings;

	// Plane scale ApplyPlaneSize last placed the label and arrows for
	FVector AppliedScale = FVector::OneVector;

	// Plane location and rotation when OnPlaneTransformUpdated last ran, to tell real moves from updates that change nothing
	FVector LastPlaneLocation = FVector::ZeroVector;
	FQuat LastPlaneRotation = FQuat::Identity;

	double StatsStartTime = 0.0;
	int32 Count = 0;

	static TArray<AThroughputTrigger*> ActiveTriggers;
};
