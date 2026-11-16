#include "FloorplanUnderlay.h"

#include "Engine/Texture2D.h"
#include "FloorplanImage.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "UObject/ConstructorHelpers.h"

namespace {
	// Parameters of the engine's Widget3DPassThrough materials (as UWidgetComponent sets them)
	const FName TextureParameter(TEXT("SlateUI"));
	const FName TintParameter(TEXT("TintColorAndOpacity"));
	const FName OpacityFromTextureParameter(TEXT("OpacityFromTexture"));
}

AFloorplanUnderlay::AFloorplanUnderlay() {
	PrimaryActorTick.bCanEverTick = false;

	// A hard reference from the class default, like the layout editor's engine shapes, so it's cooked into the .exe
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> PassThroughMaterial(TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent"));
	BaseMaterial = PassThroughMaterial.Object;

	Quad = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Quad"));
	RootComponent = Quad;
	Quad->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Quad->SetCanEverAffectNavigation(false);
	Quad->SetCastShadow(false);
	Quad->bUseAsyncCooking = false;
	SetActorEnableCollision(false);
}

void AFloorplanUnderlay::SetPicture(const FGrayImage& Image) {
	const FGrayImage Shown = SiteImport::ShrinkImage(Image, MaxTextureSize);
	if (Shown.IsEmpty()) {
		return;
	}

	// Grey in all three channels, opaque: the material's opacity comes from the tint
	Texture = UTexture2D::CreateTransient(Shown.Width, Shown.Height, PF_B8G8R8A8);
	if (!Texture) {
		return;
	}
	Texture->Filter = TF_Bilinear;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;
	Texture->SRGB = true;
	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	FColor* Pixels = static_cast<FColor*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
	for (int32 Index = 0; Index < Shown.Pixels.Num(); ++Index) {
		const uint8 Grey = Shown.Pixels[Index];
		Pixels[Index] = FColor(Grey, Grey, Grey, 255);
	}
	Mip.BulkData.Unlock();
	Texture->UpdateResource();

	if (!Material && BaseMaterial) {
		Material = UMaterialInstanceDynamic::Create(BaseMaterial, this);
		Material->SetScalarParameterValue(OpacityFromTextureParameter, 1.f);
	}
	if (Material) {
		Material->SetTextureParameterValue(TextureParameter, Texture);
		Material->SetVectorParameterValue(TintParameter, FLinearColor(1.f, 1.f, 1.f, CurrentOpacity));
	}
	RebuildQuad();
}

void AFloorplanUnderlay::SetPlanSize(const FVector2D& SizeMetres) {
	if (!SizeMetres.Equals(PlanSize)) {
		PlanSize = SizeMetres;
		RebuildQuad();
	}
}

void AFloorplanUnderlay::SetOpacity(float Opacity) {
	CurrentOpacity = FMath::Clamp(Opacity, 0.f, 1.f);
	if (Material) {
		Material->SetVectorParameterValue(TintParameter, FLinearColor(1.f, 1.f, 1.f, CurrentOpacity));
	}
}

void AFloorplanUnderlay::RebuildQuad() {
	const double HalfX = PlanSize.X * 50.0;	// m to cm, halved
	const double HalfY = PlanSize.Y * 50.0;
	const double Z = HeightAboveGround;
	// UV (0, 0) is the picture's top-left: top towards +X, left towards -Y. Seen from above, both triangles are
	// clockwise (Unreal's front face); the material is two-sided anyway
	const TArray<FVector> Vertices = { FVector(HalfX, -HalfY, Z), FVector(HalfX, HalfY, Z), FVector(-HalfX, -HalfY, Z), FVector(-HalfX, HalfY, Z) };
	const TArray<int32> Triangles = { 0, 1, 2, 1, 3, 2 };
	const TArray<FVector> Normals = { FVector::UpVector, FVector::UpVector, FVector::UpVector, FVector::UpVector };
	const TArray<FVector2D> UVs = { FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(0.0, 1.0), FVector2D(1.0, 1.0) };
	Quad->CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UVs, TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
	Quad->SetMaterial(0, Material);
}
