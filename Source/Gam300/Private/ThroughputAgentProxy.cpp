// Fill out your copyright notice in the Description page of Project Settings.


#include "ThroughputAgentProxy.h"

UThroughputAgentProxyComponent::UThroughputAgentProxyComponent()
{
	// Stays off until the pool gives it to an agent
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetCollisionObjectType(ECC_Pawn);
	// Only overlaps throughput planes (WorldDynamic). Walls and floors don't generate overlap events.
	SetCollisionResponseToAllChannels(ECR_Ignore);
	SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Overlap);
	SetGenerateOverlapEvents(true);
	SetCanEverAffectNavigation(false);
	SetHiddenInGame(true);
	SetVisibility(false);
	CastShadow = false;
}

AThroughputAgentProxyPool::AThroughputAgentProxyPool()
{
	PrimaryActorTick.bCanEverTick = false;

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AThroughputAgentProxyPool::BeginUpdate()
{
	++UpdateCount;
}

void AThroughputAgentProxyPool::PlaceProxy(FMassEntityHandle Entity, const FVector& FeetLocation, float Radius)
{
	// Sits on the floor at the agent's feet
	const FVector Center = FeetLocation + FVector(0.0, 0.0, Radius);

	if (FActiveProxy* Active = ActiveProxies.Find(Entity))
	{
		Active->PlacedUpdate = UpdateCount;
		Active->Proxy->SetWorldLocation(Center);
		return;
	}

	UThroughputAgentProxyComponent* Proxy = nullptr;
	if (!FreeProxies.IsEmpty())
	{
		Proxy = FreeProxies.Pop(EAllowShrinking::No);
	}
	else
	{
		Proxy = NewObject<UThroughputAgentProxyComponent>(this);
		Proxy->RegisterComponent();
		AllProxies.Add(Proxy);
	}

	// Moved while its collision is still off, so it only starts overlapping where the agent is
	Proxy->Entity = Entity;
	Proxy->SetSphereRadius(Radius, false);
	Proxy->SetWorldLocation(Center);
	Proxy->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	ActiveProxies.Add(Entity, FActiveProxy{ Proxy, UpdateCount });
}

void AThroughputAgentProxyPool::EndUpdate()
{
	for (auto It = ActiveProxies.CreateIterator(); It; ++It)
	{
		if (It->Value.PlacedUpdate != UpdateCount)
		{
			Release(*It->Value.Proxy);
			It.RemoveCurrent();
		}
	}
}

void AThroughputAgentProxyPool::Release(UThroughputAgentProxyComponent& Proxy)
{
	// Cleared first, so the plane doesn't count the end of the overlap when the collision is turned off
	Proxy.Entity = FMassEntityHandle();
	Proxy.SetCollisionEnabled(ECollisionEnabled::NoCollision);
	FreeProxies.Add(&Proxy);
}
