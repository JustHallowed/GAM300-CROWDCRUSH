// Fill out your copyright notice in the Description page of Project Settings.

#include "LayoutThumbnails.h"

#include "AssetCompilingManager.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "CrowdLaneZone.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "ImGuiTextureLifetime.h"
#include "LayoutEditorSystem.h"
#include "Misc/ScopeExit.h"
#include "PreviewScene.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"

DEFINE_LOG_CATEGORY_STATIC(LogLayoutThumbnails, Log, All);

namespace {
	constexpr int32 ThumbnailResolution = 128;	// Shown smaller on the button, so it is also smoothed
	constexpr float CameraFOV = 30.f;

	/** The camera looks down at the object from the front-left, so walls (long along X) show their face and top */
	const FVector ViewDirection = FVector(0.55, 0.75, -0.45).GetSafeNormal();
}

FLayoutThumbnails::FLayoutThumbnails() = default;

FLayoutThumbnails::~FLayoutThumbnails() {
	for (const TPair<int32, FThumbnail>& Pair : Thumbnails) {
		ImGuiTextureLifetime::ReleaseAfterDrawn(Pair.Value.Texture);
	}
}

UTexture2D* FLayoutThumbnails::FindOrRender(int32 TypeIndex, const FLayoutObjectType& Type) {
	if (!Type.Mesh && !Type.ActorClass) {
		return nullptr;
	}

	FThumbnail* Thumbnail = Thumbnails.Find(TypeIndex);
	if (Thumbnail && Thumbnail->Mesh == Type.Mesh && Thumbnail->ActorClass == Type.ActorClass.Get() && Thumbnail->Scale == Type.Scale) {
		return Thumbnail->Texture;
	}

	// Shaders, textures or meshes still compiling (in the editor; the .exe has none) would be captured grey or with
	// placeholder textures and never redone. Assets cover the meshes inside actor types too, e.g. the waypoint Blueprint.
	const bool bCompiling = (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) || FAssetCompilingManager::Get().GetNumRemainingAssets() > 0;
	if (bCompiling || LastRenderFrame == GFrameCounter || !InitCapture()) {
		return nullptr;
	}
	LastRenderFrame = GFrameCounter;

	if (!Thumbnail) {
		Thumbnail = &Thumbnails.Add(TypeIndex);
	}
	ImGuiTextureLifetime::ReleaseAfterDrawn(Thumbnail->Texture);
	Thumbnail->Mesh = Type.Mesh;
	Thumbnail->ActorClass = Type.ActorClass.Get();
	Thumbnail->Scale = Type.Scale;
	// If it can't be rendered, the entry still records the type, so it isn't retried every frame
	Thumbnail->Texture = Render(Type);
	return Thumbnail->Texture;
}

void FLayoutThumbnails::Remove(int32 TypeIndex) {
	FThumbnail Thumbnail;
	if (Thumbnails.RemoveAndCopyValue(TypeIndex, Thumbnail)) {
		ImGuiTextureLifetime::ReleaseAfterDrawn(Thumbnail.Texture);
	}
}

bool FLayoutThumbnails::InitScene() {
	if (Scene) {
		return Scene->GetWorld() != nullptr;
	}

	// A game preview world: no physics or audio, never ticked or begun play, so spawned actors run no gameplay code.
	// The default lighting is off because it also makes a sky light, which needs a cubemap; two lights are added below.
	Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues()
		.SetCreateDefaultLighting(false)
		.SetCreatePhysicsScene(false)
		.AllowAudioPlayback(false)
		.SetEditor(false));
	if (!Scene->GetWorld()) {
		UE_LOG(LogLayoutThumbnails, Warning, TEXT("Preview world couldn't be created, the Add palette has no pictures"));
		return false;
	}

	const double ViewYaw = ViewDirection.Rotation().Yaw;
	auto AddLight = [this](const FRotator& Direction, float Intensity) {
		UDirectionalLightComponent* Light = NewObject<UDirectionalLightComponent>(GetTransientPackage());
		Light->Mobility = EComponentMobility::Movable;
		Light->Intensity = Intensity;
		// Shadows would need several frames to settle (virtual shadow maps) and every picture is taken in one
		Light->CastShadows = false;
		Scene->AddComponent(Light, FTransform(Direction));
	};
	// Key light from above the camera's left, and a dim fill from the other side so no face is black (there's no sky)
	AddLight(FRotator(-50.0, ViewYaw + 40.0, 0.0), UE_PI);
	AddLight(FRotator(-15.0, ViewYaw - 130.0, 0.0), UE_PI * 0.35f);
	return true;
}

bool FLayoutThumbnails::InitCapture() {
	if (Capture) {
		return true;
	}
	if (!InitScene()) {
		return false;
	}

	// Linear colour before post-processing, with coverage in alpha: converted to a picture by hand in Render, so
	// tone mapping, exposure and the project's alpha settings don't matter
	CaptureTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
	CaptureTarget->RenderTargetFormat = RTF_RGBA16f;
	CaptureTarget->InitAutoFormat(ThumbnailResolution, ThumbnailResolution);
	CaptureTarget->UpdateResourceImmediate(true);

	Capture = NewObject<USceneCaptureComponent2D>(GetTransientPackage());
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	Capture->CaptureSource = SCS_SceneColorHDR;
	Capture->TextureTarget = CaptureTarget;
	Capture->FOVAngle = CameraFOV;
	// Only the object being rendered, nothing else the preview world might hold
	Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;

	FEngineShowFlags& ShowFlags = Capture->ShowFlags;
	ShowFlags.SetAtmosphere(false);
	ShowFlags.SetFog(false);
	ShowFlags.SetVolumetricFog(false);
	ShowFlags.SetLumenGlobalIllumination(false);
	ShowFlags.SetLumenReflections(false);
	ShowFlags.SetScreenSpaceReflections(false);

	// Fixed exposure, so the scene colour isn't scaled by whatever auto-exposure the project uses
	FPostProcessSettings& PostProcess = Capture->PostProcessSettings;
	PostProcess.bOverride_AutoExposureMethod = true;
	PostProcess.AutoExposureMethod = AEM_Manual;
	PostProcess.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	PostProcess.AutoExposureApplyPhysicalCameraExposure = false;
	PostProcess.bOverride_AutoExposureBias = true;
	PostProcess.AutoExposureBias = 0.f;
	Capture->PostProcessBlendWeight = 1.f;

	Scene->AddComponent(Capture, FTransform::Identity);
	return true;
}

UTexture2D* FLayoutThumbnails::Render(const FLayoutObjectType& Type) {
	const FTransform Transform(FRotator::ZeroRotator, FVector::ZeroVector, Type.Scale);

	// The same object the palette places: the mesh at the type's scale, or the type's actor (e.g. the waypoint Blueprint)
	AActor* Actor = nullptr;
	if (Type.ActorClass) {
		// Parts material like ULayoutEditorSystem::SpawnObjectAt, so a lane zone builds its parts with the type's material
		Actor = SpawnPreviewActor(*Type.ActorClass.Get(), Transform, false, Type.Material);
	} else if (AStaticMeshActor* MeshActor = Cast<AStaticMeshActor>(SpawnPreviewActor(*AStaticMeshActor::StaticClass(), Transform, false))) {
		UStaticMeshComponent* MeshComponent = MeshActor->GetStaticMeshComponent();
		MeshComponent->SetMobility(EComponentMobility::Movable);
		MeshComponent->SetStaticMesh(Type.Mesh);
		if (Type.Material) {
			MeshComponent->SetMaterial(0, Type.Material);
		}
		MeshComponent->UpdateBounds();
		Actor = MeshActor;
	}
	if (!Actor) {
		UE_LOG(LogLayoutThumbnails, Warning, TEXT("%s couldn't be spawned in the preview world, its tile has no picture"), *Type.Name);
		return nullptr;
	}
	// Only needed for this one capture: the picture is copied out before returning
	ON_SCOPE_EXIT {
		Capture->ShowOnlyActors.Reset();
		Actor->Destroy();
	};
	Actor->SetActorEnableCollision(false);

	// Framed on what shows in the game only: in the editor, actors also have hidden icons and arrows, which would
	// make the picture smaller than in the .exe
	FBox Bounds(ForceInit);
	Actor->ForEachComponent<UPrimitiveComponent>(false, [&Bounds](const UPrimitiveComponent* Primitive) {
		if (IsShownInGame(*Primitive)) {
			Bounds += Primitive->Bounds.GetBox();
		}
	});
	if (!Bounds.IsValid) {
		UE_LOG(LogLayoutThumbnails, Warning, TEXT("%s has no visible parts, its tile has no picture"), *Type.Name);
		return nullptr;
	}

	// Far enough back that the whole bounding sphere fits in the view
	const double Radius = FMath::Max(Bounds.GetExtent().Size(), 1.0);
	const double Distance = Radius / FMath::Sin(FMath::DegreesToRadians(CameraFOV * 0.5));
	Capture->SetWorldLocationAndRotation(Bounds.GetCenter() - ViewDirection * Distance, ViewDirection.Rotation());
	Capture->ShowOnlyActors = { Actor };
	Capture->CaptureScene();

	// Waits for the GPU (once per type, at most once per frame)
	TArray<FLinearColor> Pixels;
	FTextureRenderTargetResource* TargetResource = CaptureTarget->GameThread_GetRenderTargetResource();
	if (!TargetResource || !TargetResource->ReadLinearColorPixels(Pixels) || Pixels.Num() != ThumbnailResolution * ThumbnailResolution) {
		UE_LOG(LogLayoutThumbnails, Warning, TEXT("The picture of %s couldn't be read back, its tile has no picture"), *Type.Name);
		return nullptr;
	}

	TArray<FColor> Colors;
	Colors.SetNumUninitialized(Pixels.Num());
	for (int32 Index = 0; Index < Pixels.Num(); ++Index) {
		const FLinearColor& Pixel = Pixels[Index];
		// Linear to sRGB, clamped. The capture includes the (manual) exposure, so the light intensities set the brightness
		FColor& Color = Colors[Index];
		Color = FLinearColor(Pixel.R, Pixel.G, Pixel.B).ToFColor(/*bSRGB*/ true);
		// Scene captures always write inverted coverage to alpha (SceneCapturePixelShader.usf), so the background is transparent
		Color.A = static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(1.f - Pixel.A, 0.f, 1.f) * 255.f));
	}

	UTexture2D* Texture = UTexture2D::CreateTransient(ThumbnailResolution, ThumbnailResolution, PF_B8G8R8A8, NAME_None,
		TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Colors.GetData()), Colors.Num() * sizeof(FColor)));
	if (!Texture) {
		return nullptr;
	}
	Texture->SRGB = true;
	Texture->UpdateResource();
	return Texture;
}

AActor* FLayoutThumbnails::SpawnPreviewActor(UClass& Class, const FTransform& Transform, bool bWholeTransform, UMaterialInterface* PartsMaterial) {
	const ESpawnActorScaleMethod ScaleMethod = bWholeTransform ? ESpawnActorScaleMethod::OverrideRootScale : ESpawnActorScaleMethod::MultiplyWithRoot;
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags |= RF_Transient;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.TransformScaleMethod = ScaleMethod;
	// Deferred like ULayoutEditorSystem::SpawnObjectAt, so a lane zone builds its parts with PartsMaterial
	SpawnParams.bDeferConstruction = true;
	AActor* Actor = Scene->GetWorld()->SpawnActor(&Class, &Transform, SpawnParams);
	if (Actor) {
		if (ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(Actor); Zone && PartsMaterial) {
			Zone->PartsMaterial = PartsMaterial;
		}
		Actor->FinishSpawning(Transform, false, nullptr, ScaleMethod);
	}
	return Actor;
}

bool FLayoutThumbnails::IsShownInGame(const UPrimitiveComponent& Primitive) {
	return Primitive.IsRegistered() && Primitive.IsVisible() && !Primitive.bHiddenInGame && !Primitive.IsEditorOnly();
}

TArray<FLayoutObjectPart> FLayoutThumbnails::GetParts(const FLayoutObjectType& Type, const FTransform& SpawnTransform) {
	TArray<FLayoutObjectPart> Parts;
	if (!Type.ActorClass || !InitScene()) {
		return Parts;
	}

	// SpawnTransform is the actor's whole transform, as SpawnObjectAt takes it: not multiplied by its root's default scale again
	AActor* Actor = SpawnPreviewActor(*Type.ActorClass.Get(), SpawnTransform, true);
	if (!Actor) {
		return Parts;
	}
	ON_SCOPE_EXIT {
		Actor->Destroy();
	};

	// What shows in the game only, as Render frames it. Instances are capped: a ghost of thousands of components would cost
	// more than it shows
	constexpr int32 MaxInstanceParts = 256;
	Actor->ForEachComponent<UPrimitiveComponent>(false, [&Parts](const UPrimitiveComponent* Primitive) {
		if (!IsShownInGame(*Primitive)) {
			return;
		}
		if (const UBoxComponent* Box = Cast<UBoxComponent>(Primitive)) {
			const FTransform UnitCubeToBox(FQuat::Identity, FVector::ZeroVector, Box->GetUnscaledBoxExtent() * 2.0 / FLayoutObjectPart::CubeSize);
			Parts.Add({ nullptr, UnitCubeToBox * Box->GetComponentTransform() });
			return;
		}
		const UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(Primitive);
		UStaticMesh* Mesh = MeshComponent ? MeshComponent->GetStaticMesh() : nullptr;
		if (!Mesh) {
			return;
		}
		if (const UInstancedStaticMeshComponent* InstancedMeshComponent = Cast<UInstancedStaticMeshComponent>(MeshComponent)) {
			for (int32 InstanceIndex = 0; InstanceIndex < FMath::Min(InstancedMeshComponent->GetInstanceCount(), MaxInstanceParts); ++InstanceIndex) {
				FTransform InstanceTransform;
				if (InstancedMeshComponent->GetInstanceTransform(InstanceIndex, InstanceTransform, /*bWorldSpace*/ true)) {
					Parts.Add({ Mesh, InstanceTransform });
				}
			}
			return;
		}
		Parts.Add({ Mesh, MeshComponent->GetComponentTransform() });
	});
	return Parts;
}

void FLayoutThumbnails::AddReferencedObjects(FReferenceCollector& Collector) {
	Collector.AddReferencedObject(Capture);
	Collector.AddReferencedObject(CaptureTarget);
	for (TPair<int32, FThumbnail>& Pair : Thumbnails) {
		Collector.AddReferencedObject(Pair.Value.Mesh);
		Collector.AddReferencedObject(Pair.Value.ActorClass);
		Collector.AddReferencedObject(Pair.Value.Texture);
	}
}
