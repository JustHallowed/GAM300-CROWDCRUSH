// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/SphereComponent.h"
#include "GameFramework/Actor.h"
#include "Mass/EntityHandle.h"
#include "ThroughputAgentProxy.generated.h"

/**
 * Invisible sphere at the feet of a Mass agent near a throughput plane. It follows the agent so the plane gets real overlap events.
 * Query-only and overlap-only: it never blocks anything, affects the navmesh or shows up in traces.
 */
UCLASS(ClassGroup = (Crowd))
class CROWDANALYTICS_API UThroughputAgentProxyComponent : public USphereComponent
{
	GENERATED_BODY()

public:
	UThroughputAgentProxyComponent();

	// The agent this sphere follows. Unset while the sphere is in the pool.
	FMassEntityHandle Entity;
};

/**
 * Owns the proxy spheres of one world and reuses them. Spawned at runtime by UThroughputAgentProxyProcessor,
 * never saved.
 */
UCLASS(Transient, NotPlaceable)
class CROWDANALYTICS_API AThroughputAgentProxyPool : public AActor
{
	GENERATED_BODY()

public:
	AThroughputAgentProxyPool();

	// Every frame: BeginUpdate, PlaceProxy for every agent that needs a sphere, then EndUpdate, which takes the
	// spheres back from the other agents
	void BeginUpdate();
	void PlaceProxy(FMassEntityHandle Entity, const FVector& FeetLocation, float Radius);
	void EndUpdate();

	int32 GetNumActive() const { return ActiveProxies.Num(); }
	int32 GetNumTotal() const { return AllProxies.Num(); }

private:
	void Release(UThroughputAgentProxyComponent& Proxy);

	struct FActiveProxy
	{
		UThroughputAgentProxyComponent* Proxy = nullptr;
		uint32 PlacedUpdate = 0;
	};

	UPROPERTY()
	TArray<TObjectPtr<UThroughputAgentProxyComponent>> AllProxies;

	TArray<UThroughputAgentProxyComponent*> FreeProxies;
	TMap<FMassEntityHandle, FActiveProxy> ActiveProxies;
	uint32 UpdateCount = 0;
};
