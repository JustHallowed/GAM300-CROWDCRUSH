// capture_view
#include "AgentTools.h"

#include "Components/DecalComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "DensityHeatmap.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "LayoutEditorSystem.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "TextureResource.h"

using namespace AgentTools;

namespace {
	constexpr int32 MinResolution = 128;
	constexpr int32 MaxResolution = 1024;
	constexpr int32 DefaultResolution = 768;

	// Shortest side of the picture, in pixels, however elongated the area
	constexpr int32 MinPixels = 16;

	// Margin around the layout bounds when no area is given, as a share of their size (at least 2 m)
	constexpr double BoundsMargin = 0.05;

	// Height of the camera above the highest point of the area
	constexpr double CameraClearance = 1000.0;

	/** The editor camera (free-fly pawn) and what it owns (the gizmo): kept out of the picture. */
	void HidePlayerTools(UWorld& World, USceneCaptureComponent2D& Capture) {
		for (FConstPlayerControllerIterator It = World.GetPlayerControllerIterator(); It; ++It) {
			APawn* Pawn = It->IsValid() ? (*It)->GetPawn() : nullptr;
			if (!Pawn) {
				continue;
			}
			Capture.HiddenActors.Add(Pawn);
			for (TActorIterator<AActor> ActorIt(&World); ActorIt; ++ActorIt) {
				if (ActorIt->GetOwner() == Pawn) {
					Capture.HiddenActors.Add(*ActorIt);
				}
			}
		}
	}

	/** Renders Capture into a Width x Height target and returns its pixels, or false (no renderer, e.g. -nullrhi). */
	bool RenderPixels(USceneCaptureComponent2D& Capture, int32 Width, int32 Height, TArray<FColor>& OutPixels) {
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
		Target->RenderTargetFormat = RTF_RGBA8;
		Target->ClearColor = FLinearColor::Black;
		Target->InitAutoFormat(Width, Height);
		Target->UpdateResourceImmediate(true);
		Capture.TextureTarget = Target;
		Capture.CaptureScene();
		FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
		return Resource && Resource->ReadPixels(OutPixels) && OutPixels.Num() == Width * Height;
	}

	void RunCaptureView(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		// Area in cm: the given one, or the layout's bounds with a margin
		const FBox Bounds = Layout.GetLayoutBounds();
		FVector2D Center;
		FVector2D Size;
		FString Error;
		const bool bHasCenter = ReadVector2D(Args, TEXT("center"), Center, Error);
		const bool bHasSize = Error.IsEmpty() && ReadVector2D(Args, TEXT("size"), Size, Error);
		if (!Error.IsEmpty()) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}
		if (!Bounds.IsValid && !(bHasCenter && bHasSize)) {
			Done(FLayoutAgentToolResult::Error(TEXT("The layout is empty: give center and size.")));
			return;
		}
		const double Margin = Bounds.IsValid ? FMath::Max(200.0, Bounds.GetSize().GetMax() * BoundsMargin) : 0.0;
		const FVector2D AreaCenter = bHasCenter ? Center * CmPerMetre : FVector2D(Bounds.GetCenter());
		const FVector2D AreaSize = (bHasSize ? Size * CmPerMetre : FVector2D(Bounds.GetSize()) + 2.0 * Margin).ComponentMax(FVector2D(100.0));
		const double Top = (Bounds.IsValid ? Bounds.Max.Z : 0.0) + CameraClearance;

		// Image: width along Y, height along X (top = +X)
		int32 Resolution = DefaultResolution;
		Args.TryGetNumberField(TEXT("resolution"), Resolution);
		Resolution = FMath::Clamp(Resolution, MinResolution, MaxResolution);
		const double Aspect = AreaSize.Y / AreaSize.X;
		const int32 Width = Aspect >= 1.0 ? Resolution : FMath::Max(MinPixels, FMath::RoundToInt32(Resolution * Aspect));
		const int32 Height = Aspect >= 1.0 ? FMath::Max(MinPixels, FMath::RoundToInt32(Resolution / Aspect)) : Resolution;
		// The camera covers AreaSize.Y across; along X it covers what the picture's shape gives (more than asked when
		// MinPixels rounded a thin area up)
		const FVector2D Covered(AreaSize.Y * Height / Width, AreaSize.Y);

		bool bLit = false;
		Args.TryGetBoolField(TEXT("lit"), bLit);
		bool bShowHeatmap = false;
		Args.TryGetBoolField(TEXT("heatmap"), bShowHeatmap);

		// Heatmaps shown for the picture only, and the camera, are put back however this returns
		TArray<ADensityHeatmap*> HeatmapsToHide;
		ASceneCapture2D* Camera = nullptr;
		ON_SCOPE_EXIT {
			if (Camera) {
				Camera->Destroy();
			}
			for (ADensityHeatmap* Heatmap : HeatmapsToHide) {
				Heatmap->SetHeatmapVisible(false);
			}
		};
		if (bShowHeatmap) {
			for (TActorIterator<ADensityHeatmap> It(&World); It; ++It) {
				if (It->Decal && !It->Decal->IsVisible()) {
					It->SetHeatmapVisible(true);
					HeatmapsToHide.Add(*It);
				}
			}
		}

		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags = RF_Transient;
		Camera = World.SpawnActor<ASceneCapture2D>(FVector(AreaCenter, Top), FRotator(-90.0, 0.0, 0.0), SpawnParams);
		if (!Camera) {
			Done(FLayoutAgentToolResult::Error(TEXT("Couldn't create the capture camera.")));
			return;
		}
		USceneCaptureComponent2D* Capture = Camera->GetCaptureComponent2D();
		Capture->ProjectionType = ECameraProjectionMode::Orthographic;
		Capture->OrthoWidth = AreaSize.Y;	// Image width covers Y
		// Flat colours (base colour) are clearest for reading the layout, but leave out decals: the heatmap needs the lit scene
		Capture->CaptureSource = bLit || bShowHeatmap ? SCS_FinalColorLDR : SCS_BaseColor;
		Capture->bCaptureEveryFrame = false;
		Capture->bCaptureOnMovement = false;
		HidePlayerTools(World, *Capture);

		TArray<FColor> Pixels;
		if (!RenderPixels(*Capture, Width, Height, Pixels)) {
			Done(FLayoutAgentToolResult::Error(TEXT("Couldn't read the picture back (no renderer, e.g. -nullrhi?).")));
			return;
		}
		for (FColor& Pixel : Pixels) {
			Pixel.A = 255;	// Base colour leaves alpha at 0
		}

		IImageWrapperModule& ImageWrappers = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		const TSharedPtr<IImageWrapper> Png = ImageWrappers.CreateImageWrapper(EImageFormat::PNG);
		if (!Png || !Png->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), Width, Height, ERGBFormat::BGRA, 8)) {
			Done(FLayoutAgentToolResult::Error(TEXT("Couldn't encode the picture.")));
			return;
		}

		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetNumberField(TEXT("width"), Width);
		Json->SetNumberField(TEXT("height"), Height);
		Json->SetArrayField(TEXT("min"), ToJson((AreaCenter - Covered / 2.0) / CmPerMetre));
		Json->SetArrayField(TEXT("max"), ToJson((AreaCenter + Covered / 2.0) / CmPerMetre));
		Json->SetField(TEXT("metres_per_pixel"), Number(AreaSize.Y / CmPerMetre / Width));
		Json->SetStringField(TEXT("orientation"), TEXT("top of the image = +X (max_x), right = +Y (max_y)"));

		FLayoutAgentToolResult Result = FLayoutAgentToolResult::Ok(Json);
		Result.Png = TArray<uint8>(Png->GetCompressed());
		Done(MoveTemp(Result));
	}
}

void AgentTools::RegisterCaptureTool(FMcpServer& Server) {
	AddLayoutTool(Server, TEXT("capture_view"),
		TEXT("Renders the layout from straight above (orthographic) and returns a PNG. The image's top is +X and its right is +Y; "
			"the result gives the world area it covers, so pixel (u from the left, v from the top) is at x = max_x - v/height*(max_x-min_x), "
			"y = min_y + u/width*(max_y-min_y). Default area: the whole layout, in flat colours (agents are dark dots). heatmap=true "
			"shows the density heatmap on the floor in the lit scene (green A to purple F)."),
		TEXT(R"({"type":"object","properties":{
			"center":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2,"description":"Centre [x,y] in metres."},
			"size":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2,"description":"Area [size along x, size along y] in metres."},
			"resolution":{"type":"integer","minimum":128,"maximum":1024,"description":"Longest side in pixels (default 768)."},
			"heatmap":{"type":"boolean"},
			"lit":{"type":"boolean","description":"Lit scene as in the game instead of flat colours (default false)."}
		}})"),
		RunCaptureView);
}
