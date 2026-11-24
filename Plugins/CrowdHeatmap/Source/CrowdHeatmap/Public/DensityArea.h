#pragma once

#include "CoreMinimal.h"
#include "DensityHeatmapTypes.h"
#include "GameFramework/Actor.h"
#include "DensityArea.generated.h"

class UBoxComponent;

/**
 * A box marking part of a station as a kind of area for the density heatmap (layout editor type "Density Area"): the
 * heatmap cells under it are judged by that kind's Fruin table (a platform or a queue before the gantries: Queuing).
 * Drawn as lines in its kind's colour; blocks no trace channel (placing on what's under it, other clicks and the crowd
 * audio's probes pass through it: the layout editor finds it with a trace of its own), no navmesh effect. Its scale is
 * its size in metres, its pivot its middle; it marks the levels its height reaches into, so keep it on its own floor.
 * Where boxes overlap, the one placed last wins; they also win over the stairway an escalator gives its cells.
 */
UCLASS()
class CROWDHEATMAP_API ADensityArea : public AActor {
	GENERATED_BODY()

public:
	// A 5 x 5 m box, 2 m high: queuing
	ADensityArea();

	virtual void OnConstruction(const FTransform& Transform) override;

	UPROPERTY(EditAnywhere, Category = "Density Area")
	EFruinAreaType AreaType = EFruinAreaType::Queuing;

	// Changes its kind of area (and colour)
	void SetAreaType(EFruinAreaType InAreaType);

	// The box as the heatmap takes it
	FDensityAreaBox GetAreaBox() const;

	// Lets traces against its box alone find it (UPrimitiveComponent::LineTraceComponent, the layout editor's clicks): query
	// collision on, but every channel ignored, so no channel trace (Visibility included) ever hits it. Off by default
	void SetClickable(bool bClickable);

	// The box marking it out (what the layout editor's clicks trace against)
	UBoxComponent* GetBox() const { return Box; }

	// How far above the floor its pivot is (half its height). Right on the class default object too, which the layout editor
	// asks before placing one
	double GetHalfHeight() const;

	// The colour its outline is drawn in for a kind of area (the layout editor's legend uses the same)
	static FColor GetAreaTypeColor(EFruinAreaType Type);

protected:
	// 1 m across before scaling (extent 50 cm), so its scale in metres is its size; drawn as lines
	UPROPERTY(VisibleAnywhere, Category = "Density Area")
	TObjectPtr<UBoxComponent> Box;

private:
	void UpdateColor();
};
