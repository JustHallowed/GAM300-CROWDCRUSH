#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ReplayPreviewActor.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UStaticMesh;

/**
 * Draws the recorded crowd while the timeline is scrubbed. Mass doesn't run while the game is paused, so the live crowd
 * can't be moved to the past; it is hidden and this one instanced mesh shows the recorded agents instead.
 * Spawned by UCrowdReplaySubsystem for the time it scrubs, never placed.
 */
UCLASS(Transient, NotPlaceable)
class CROWDREPLAY_API AReplayPreviewActor : public AActor {
	GENERATED_BODY()

public:
	AReplayPreviewActor();

	/** The mesh each agent is drawn with. LocalTransform: the mesh's offset from the agent (the Mass mesh description's). */
	void SetMesh(UStaticMesh* Mesh, const FTransform& LocalTransform, TConstArrayView<TObjectPtr<UMaterialInterface>> Materials, UMaterialInterface* OverrideMaterial);

	/** One instance per agent at these transforms (world space) */
	void ShowAgents(const TArray<FTransform>& AgentTransforms);

private:
	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> Instances;

	FTransform MeshLocalTransform = FTransform::Identity;

	/** Scratch, kept to avoid an allocation per frame while dragging */
	TArray<FTransform> InstanceTransforms;
};
