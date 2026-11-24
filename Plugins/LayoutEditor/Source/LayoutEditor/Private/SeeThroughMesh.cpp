#include "SeeThroughMesh.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace SeeThroughMesh {
	const FName TextureParameter(TEXT("SlateUI"));
	const FName TintParameter(TEXT("TintColorAndOpacity"));
	const FName OpacityFromTextureParameter(TEXT("OpacityFromTexture"));

	UMaterialInstanceDynamic* MakeTintedMaterial(UMaterialInterface& PassThrough, UObject* Outer, const FLinearColor& Tint) {
		// A white pixel tinted with the colour and opacity (the material's tint)
		UTexture2D* White = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
		FColor* Pixel = static_cast<FColor*>(White->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		*Pixel = FColor::White;
		White->GetPlatformData()->Mips[0].BulkData.Unlock();
		White->UpdateResource();

		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(&PassThrough, Outer);
		Material->SetTextureParameterValue(TextureParameter, White);
		Material->SetScalarParameterValue(OpacityFromTextureParameter, 1.f);
		Material->SetVectorParameterValue(TintParameter, Tint);
		return Material;
	}

	AStaticMeshActor* SpawnActor(UWorld& World, UStaticMesh& Mesh, UMaterialInterface& PassThrough, const FLinearColor& Tint, bool bHiddenInGame) {
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.bDeferConstruction = true;
		AStaticMeshActor* Actor = World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, Params);
		if (!Actor) {
			return nullptr;
		}
		UStaticMeshComponent* MeshComponent = Actor->GetStaticMeshComponent();
		MeshComponent->SetMobility(EComponentMobility::Movable);
		MeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		MeshComponent->SetCanEverAffectNavigation(false);
		MeshComponent->SetCastShadow(false);
		MeshComponent->SetStaticMesh(&Mesh);
		MeshComponent->SetMaterial(0, MakeTintedMaterial(PassThrough, Actor, Tint));

		Actor->SetActorEnableCollision(false);
		if (bHiddenInGame) {
			Actor->SetActorHiddenInGame(true);
		}
		Actor->FinishSpawning(FTransform::Identity);
		return Actor;
	}
}
