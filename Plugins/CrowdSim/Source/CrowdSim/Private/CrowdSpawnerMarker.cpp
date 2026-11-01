#include "CrowdSpawnerMarker.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

namespace CrowdSpawnerMarker {
	const TCHAR* const DefaultEntityConfigPath = TEXT("/Game/Mass/Config/DA_CrowdAgent.DA_CrowdAgent");

	namespace {
		// Marker disc size in cm. The engine's Cylinder mesh is 100 cm across and 100 cm tall, with its pivot at the centre.
		constexpr double MarkerDiameter = 100.0;
		constexpr double MarkerThickness = 4.0;
		constexpr double CylinderMeshSize = 100.0;

		const FLinearColor MarkerColor(1.f, 0.45f, 0.1f);
		constexpr float MarkerOpacity = 0.6f;
	}

	UStaticMeshComponent* CreateMarker(AActor& Owner, USceneComponent* Parent) {
		// Loaded in the constructor so the assets are always included in packaged builds. 
		// The throughput gate's tint material is translucent, with Color and Opacity parameters.
		static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		static ConstructorHelpers::FObjectFinder<UMaterialInterface> TintMaterial(TEXT("/Game/CrowdCrush/M_ThroughputTint.M_ThroughputTint"));

		// Lies on the floor with its bottom at the spawner's pivot
		UStaticMeshComponent* Marker = Owner.CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Marker"));
		Marker->SetupAttachment(Parent);
		Marker->SetMobility(EComponentMobility::Movable);
		Marker->SetStaticMesh(CylinderMesh.Object);
		Marker->SetMaterial(0, TintMaterial.Object);	// A UPROPERTY of the component, so it is a hard reference and cooked
		Marker->SetRelativeLocation(FVector(0.0, 0.0, 0.5 * MarkerThickness));
		Marker->SetRelativeScale3D(FVector(MarkerDiameter, MarkerDiameter, MarkerThickness) / CylinderMeshSize);
		Marker->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Marker->SetCollisionObjectType(ECC_WorldDynamic);
		Marker->SetCollisionResponseToAllChannels(ECR_Ignore);
		Marker->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
		Marker->SetGenerateOverlapEvents(false);
		Marker->SetCanEverAffectNavigation(false);
		Marker->SetCastShadow(false);
		Marker->bReceivesDecals = false;
		return Marker;
	}

	void ApplyTint(UStaticMeshComponent& Marker) {
		if (Marker.GetMaterial(0) == nullptr || Marker.GetMaterial(0)->IsA<UMaterialInstanceDynamic>()) {
			return;
		}
		
		UMaterialInstanceDynamic* MarkerMID = Marker.CreateDynamicMaterialInstance(0);
		MarkerMID->SetVectorParameterValue(TEXT("Color"), MarkerColor);
		MarkerMID->SetScalarParameterValue(TEXT("Opacity"), MarkerOpacity);
	}
}
