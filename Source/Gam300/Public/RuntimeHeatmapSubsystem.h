#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RuntimeHeatmapSubsystem.generated.h"

class ADensityHeatmap;
class UMaterialInterface;

UCLASS()
class GAM300_API URuntimeHeatmapSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	URuntimeHeatmapSubsystem();

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** The heatmap this subsystem created, or null if the map has its own (or nothing is placed yet). */
	ADensityHeatmap* GetCreatedHeatmap() const { return Heatmap; }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** True if the level has a heatmap of its own (not the one created here). */
	bool HasLevelHeatmap() const;

	/** Creates the heatmap, or grows its area, to cover every layout object. It never shrinks, so moves don't reset it. */
	void FitToLayout();

	bool bLevelHasHeatmap = false;
	float TimeUntilFit = 0.f;

	/** Area currently measured */
	FBox CoveredArea{ ForceInit };

	UPROPERTY(Transient)
	TObjectPtr<ADensityHeatmap> Heatmap;

	/** Hard reference so the material is cooked into the packaged game */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> HeatmapMaterial;
};
