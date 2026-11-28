#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "LayoutObjectSettings.generated.h"

class UMaterialInterface;

/**
 * How the objects the layout editor places look (Project Settings -> Game -> Layout Objects). Read by ULayoutEditorSystem
 * when a level starts. The materials are loaded by path: keep their folder in DirectoriesToAlwaysCook (DefaultGame.ini)
 * so they ship in the .exe.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Layout Objects"))
class LAYOUTEDITOR_API ULayoutObjectSettings : public UDeveloperSettings {
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	static const ULayoutObjectSettings* Get() { return GetDefault<ULayoutObjectSettings>(); }

	// One per kind of object, so each kind reads at a glance. None: the engine shapes' own material
	UPROPERTY(Config, EditAnywhere, Category = "Materials", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> WallMaterial;

	UPROPERTY(Config, EditAnywhere, Category = "Materials", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> PillarMaterial;

	UPROPERTY(Config, EditAnywhere, Category = "Materials", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> BarrierMaterial;

	UPROPERTY(Config, EditAnywhere, Category = "Materials", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> BoxMaterial;

	// Both escalator types: their slab, landings and sides
	UPROPERTY(Config, EditAnywhere, Category = "Materials", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> EscalatorMaterial;

	// Both gantry types: their cabinets
	UPROPERTY(Config, EditAnywhere, Category = "Materials", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> GantryMaterial;

	// Placed floors. None: the engine's level template grid
	UPROPERTY(Config, EditAnywhere, Category = "Materials", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> FloorMaterial;
};
