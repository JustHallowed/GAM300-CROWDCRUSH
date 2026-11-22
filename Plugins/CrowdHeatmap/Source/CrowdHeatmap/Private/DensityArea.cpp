#include "DensityArea.h"
#include "Components/BoxComponent.h"

ADensityArea::ADensityArea() {
	PrimaryActorTick.bCanEverTick = false;

	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Box"));
	Box->SetBoxExtent(FVector(50.f));
	Box->SetRelativeScale3D(FVector(5.f, 5.f, 2.f));
	Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Box->SetCanEverAffectNavigation(false);
	Box->SetLineThickness(2.f);
	Box->SetHiddenInGame(false);
	RootComponent = Box;
	UpdateColor();
}

void ADensityArea::OnConstruction(const FTransform& Transform) {
	Super::OnConstruction(Transform);
	UpdateColor();
}

void ADensityArea::SetAreaType(EFruinAreaType InAreaType) {
	AreaType = InAreaType;
	UpdateColor();
}

FDensityAreaBox ADensityArea::GetAreaBox() const {
	FDensityAreaBox AreaBox;
	AreaBox.Transform = Box->GetComponentTransform();
	AreaBox.Extent = Box->GetUnscaledBoxExtent();
	AreaBox.Type = AreaType;
	return AreaBox;
}

void ADensityArea::SetClickable(bool bClickable) {
	Box->SetCollisionEnabled(bClickable ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
	Box->SetCollisionResponseToAllChannels(ECR_Ignore);
	if (bClickable) {
		Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	}
}

double ADensityArea::GetHalfHeight() const {
	// The box is the root, so its relative scale is the actor's
	return Box->GetUnscaledBoxExtent().Z * FMath::Abs(Box->GetRelativeScale3D().Z);
}

FColor ADensityArea::GetAreaTypeColor(EFruinAreaType Type) {
	switch (Type) {
	case EFruinAreaType::Stairway: return FColor(255, 150, 40);
	case EFruinAreaType::Queuing:  return FColor(190, 90, 255);
	default:                       return FColor(80, 220, 120);
	}
}

void ADensityArea::UpdateColor() {
	Box->ShapeColor = GetAreaTypeColor(AreaType);
	Box->MarkRenderStateDirty();
}
