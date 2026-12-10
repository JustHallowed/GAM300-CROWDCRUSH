// capture_view
#include "AgentTools.h"

#include "CaptureOverlay.h"
#include "Components/DecalComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "CrowdAgentInspector.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdReplaySubsystem.h"
#include "CrowdSimulationSubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "LayoutEditorSystem.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"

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

	// lit=true pictures (and the heatmap overlay's fixed pass): how many stops brighter than the capture's fixed exposure. Seen from high above, the darkroom-lit station
	// came out black and the heatmap barely showed; at 7 the heatmap is vivid (tried 2026-12-09: 0, 2, 4, 7, 10). Floors and walls stay dark
	constexpr double DefaultLitExposure = 7.0;
	constexpr double MinExposure = 0.0;
	constexpr double MaxExposure = 10.0;

	// heatmap without lit: the heatmap is what changes in the lit picture when it is shown (two lit captures at DefaultLitExposure, whatever
	// exposure says): pixels that change by more than this in a channel are laid over the flat colours. Floorplan pictures, planes and
	// glowing parts are in both, so they stay out
	constexpr uint8 MinHeatmapChange = 24;

	// Agents as dots (agents = personality, state or failing): their size in metres (about a body's width), at least / at most in pixels
	constexpr double AgentDotMetres = 0.5;
	constexpr int32 MinAgentDotPixels = 1;
	constexpr int32 MaxAgentDotPixels = 6;

	// agents = state / failing: the colours, named in agents_legend. Off the heatmap's hues only where they can be: these are drawn over it
	const FColor WalkingColor(255, 255, 255);
	// agents = failing: those whose last walk didn't fail
	const FColor FineColor = WalkingColor;
	const FColor QueuedColor(255, 220, 0);
	const FColor DwellingColor(80, 140, 255);
	const FColor RidingColor(255, 0, 255);
	const FColor FailingColor(255, 40, 40);
	const FColor OtherStateColor(150, 150, 150);
	// agents = personality: an agent without a profile
	const FColor NoPersonalityColor(160, 160, 160);

	enum class EAgentDrawing : uint8 { Mesh, Personality, State, Failing, None };

	/** Whether agents are drawn as dots (and the crowd's own mesh left out) */
	bool DrawsAgentDots(EAgentDrawing Drawing) {
		return Drawing != EAgentDrawing::Mesh && Drawing != EAgentDrawing::None;
	}

	/** The agents option's value, or unset for an unknown one */
	TOptional<EAgentDrawing> FindAgentDrawing(const FString& Name) {
		if (Name.IsEmpty() || Name.Equals(TEXT("mesh"), ESearchCase::IgnoreCase)) return EAgentDrawing::Mesh;
		if (Name.Equals(TEXT("personality"), ESearchCase::IgnoreCase)) return EAgentDrawing::Personality;
		if (Name.Equals(TEXT("state"), ESearchCase::IgnoreCase)) return EAgentDrawing::State;
		if (Name.Equals(TEXT("failing"), ESearchCase::IgnoreCase)) return EAgentDrawing::Failing;
		if (Name.Equals(TEXT("none"), ESearchCase::IgnoreCase)) return EAgentDrawing::None;
		return {};
	}

	FString ToHex(const FColor& Color) {
		return FString::Printf(TEXT("#%02X%02X%02X"), Color.R, Color.G, Color.B);
	}

	/** An agent's dot colour, and what it means for the legend */
	FColor GetAgentColor(const FCrowdAgentSnapshot& Agent, EAgentDrawing Drawing, FString& OutMeaning) {
		switch (Drawing) {
			case EAgentDrawing::Personality: {
				const UCrowdPersonalityProfile* Profile = Agent.Profile.Get();
				OutMeaning = Profile ? Profile->GetDisplayName() : TEXT("(no personality)");
				return Profile ? Profile->DebugColor.ToFColor(true) : NoPersonalityColor;
			}
			case EAgentDrawing::Failing:
				OutMeaning = Agent.bLastWalkFailed ? TEXT("last walk failed") : TEXT("fine");
				return Agent.bLastWalkFailed ? FailingColor : FineColor;
			default:
				break;
		}
		// What it is doing: riding and queuing by the lift's and the queues' own word (a queued agent's last walk may have failed before it
		// joined), the rest by its ST_Crowd state
		if (Agent.LiftStep == CrowdLift::ELegStep::Riding) {
			OutMeaning = TEXT("riding a lift");
			return RidingColor;
		}
		if (Agent.bQueued) {
			OutMeaning = TEXT("queuing");
			return QueuedColor;
		}
		if (Agent.State == CrowdAgentInspector::RetryStateName) {
			OutMeaning = TEXT("retrying after a failed walk");
			return FailingColor;
		}
		if (Agent.State == CrowdAgentInspector::WalkStateName) {
			OutMeaning = TEXT("walking");
			return WalkingColor;
		}
		if (Agent.State == CrowdAgentInspector::DwellStateName) {
			OutMeaning = TEXT("dwelling");
			return DwellingColor;
		}
		OutMeaning = TEXT("other state");
		return OtherStateColor;
	}

	/**
	 * Draws Agents (within ZRangeCm) as dots coloured as Drawing says, a body's width across at MetresPerPixel, and adds each colour's
	 * meaning to OutLegend once ({meaning, color}). Returns how many were drawn
	 */
	int32 DrawAgentDots(TConstArrayView<FCrowdAgentSnapshot> Agents, EAgentDrawing Drawing, const TOptional<FVector2D>& ZRangeCm,
		const CaptureOverlay::FPictureFrame& Frame, double MetresPerPixel, TArray<FColor>& Pixels, TArray<TSharedPtr<FJsonValue>>& OutLegend) {
		TArray<CaptureOverlay::FDot> Dots;
		TSet<FString> Listed;
		for (const FCrowdAgentSnapshot& Agent : Agents) {
			if (ZRangeCm && (Agent.Location.Z < ZRangeCm->X || Agent.Location.Z > ZRangeCm->Y)) {
				continue;
			}
			FString Meaning;
			const FColor Color = GetAgentColor(Agent, Drawing, Meaning);
			const FString Hex = ToHex(Color);
			// Two personalities may share a name: each meaning and colour once
			if (!Listed.Contains(Meaning + Hex)) {
				Listed.Add(Meaning + Hex);
				TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("meaning"), Meaning);
				Entry->SetStringField(TEXT("color"), Hex);
				OutLegend.Add(MakeShared<FJsonValueObject>(Entry));
			}
			Dots.Add({ Agent.Location, Color });
		}
		const int32 DotRadius = FMath::Clamp(FMath::RoundToInt32(AgentDotMetres / MetresPerPixel / 2.0), MinAgentDotPixels, MaxAgentDotPixels);
		CaptureOverlay::DrawDots(Pixels, Frame, Dots, DotRadius);
		return Dots.Num();
	}

	/** The editor camera (free-fly pawn) and what it owns (the gizmo): kept out of the picture. */
	void HidePlayerTools(UWorld& World, USceneCaptureComponent2D& Capture) {
		UCrowdSimulationSubsystem::ForEachPlayerTool(World, [&Capture](AActor& Actor) { Capture.HiddenActors.Add(&Actor); });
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
		bool bShowNavmesh = false;
		Args.TryGetBoolField(TEXT("navmesh"), bShowNavmesh);
		FString AgentsName;
		Args.TryGetStringField(TEXT("agents"), AgentsName);
		const TOptional<EAgentDrawing> AgentDrawing = FindAgentDrawing(AgentsName);
		if (!AgentDrawing) {
			Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("Unknown agents '%s' (mesh, personality, state, failing, none)."), *AgentsName)));
			return;
		}
		if (const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World); Replay && Replay->IsScrubbing() && DrawsAgentDots(*AgentDrawing)) {
			Done(FLayoutAgentToolResult::Error(TEXT("The timeline shows the past: agent dots are the live crowd's. Use agents=mesh, or go back to live (simulation).")));
			return;
		}
		double Exposure = DefaultLitExposure;
		Args.TryGetNumberField(TEXT("exposure"), Exposure);
		Exposure = FMath::Clamp(Exposure, MinExposure, MaxExposure);
		// One floor: z_range is [min, max] height in metres, kept in cm
		TOptional<FVector2D> ZRangeCm;
		if (FVector2D Range; ReadVector2D(Args, TEXT("z_range"), Range, Error)) {
			ZRangeCm = FVector2D(FMath::Min(Range.X, Range.Y), FMath::Max(Range.X, Range.Y)) * CmPerMetre;
		} else if (!Error.IsEmpty()) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}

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
				if (!It->IsHeatmapVisible()) {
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
		// Flat colours (base colour) are clearest for reading the layout, but leave out decals: the heatmap is taken from the lit scene and laid
		// over them (below)
		Capture->CaptureSource = bLit ? SCS_FinalColorLDR : SCS_BaseColor;
		// Lit: a fixed exposure (a capture has no eye adaptation of its own), as the editor's thumbnails, Exposure stops brighter. The bias is
		// negated: with this manual set-up a positive bias darkened the capture (seen 2026-12-09)
		FPostProcessSettings& PostProcess = Capture->PostProcessSettings;
		PostProcess.bOverride_AutoExposureMethod = true;
		PostProcess.AutoExposureMethod = AEM_Manual;
		PostProcess.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		PostProcess.AutoExposureApplyPhysicalCameraExposure = false;
		PostProcess.bOverride_AutoExposureBias = true;
		PostProcess.AutoExposureBias = -float(Exposure);
		Capture->PostProcessBlendWeight = 1.f;
		Capture->bCaptureEveryFrame = false;
		Capture->bCaptureOnMovement = false;
		HidePlayerTools(World, *Capture);
		// Agents drawn as dots, or not at all: the crowd's own mesh (and the replay's preview of it) left out. The crowd is read first: while
		// Mass is processing it can't be, and the mesh then stays
		TArray<FCrowdAgentSnapshot> Agents;
		bool bAgentsRead = true;
		if (DrawsAgentDots(*AgentDrawing)) {
			bAgentsRead = CrowdAgentInspector::CollectAgents(World, Agents);
		}
		if (*AgentDrawing != EAgentDrawing::Mesh && bAgentsRead) {
			if (const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World)) {
				TArray<AActor*> CrowdActors;
				Replay->GetCrowdDrawingActors(CrowdActors);
				for (AActor* CrowdActor : CrowdActors) {
					Capture->HiddenActors.Add(CrowdActor);
				}
			}
		}
		// One floor: every part wholly above it (the floors over it, their walls, floorplan pictures, the heatmap's planes) is left out of
		// the picture, part by part by its own bounds (an actor can reach from one floor to the next; parts without collision count too).
		// The agents' mesh is one for the whole crowd: with it those of every floor are drawn (as dots, only this floor's)
		if (ZRangeCm) {
			for (TObjectIterator<UPrimitiveComponent> It; It; ++It) {
				if (It->GetWorld() == &World && It->IsRegistered() && It->Bounds.Origin.Z - It->Bounds.BoxExtent.Z > ZRangeCm->Y) {
					Capture->HiddenComponents.Add(*It);
				}
			}
		}

		TArray<FColor> Pixels;
		if (!RenderPixels(*Capture, Width, Height, Pixels)) {
			Done(FLayoutAgentToolResult::Error(TEXT("Couldn't read the picture back (no renderer, e.g. -nullrhi?).")));
			return;
		}
		for (FColor& Pixel : Pixels) {
			Pixel.A = 255;	// Base colour leaves alpha at 0
		}
		// The heatmap on the flat colours: the lit scene with and without it, at the default exposure, and what it changes laid over them
		if (bShowHeatmap && !bLit) {
			Capture->CaptureSource = SCS_FinalColorLDR;
			PostProcess.AutoExposureBias = -float(DefaultLitExposure);
			TArray<FColor> WithHeatmap, WithoutHeatmap;
			bool bRendered = RenderPixels(*Capture, Width, Height, WithHeatmap);
			TArray<ADensityHeatmap*> Shown;
			for (TActorIterator<ADensityHeatmap> It(&World); It; ++It) {
				if (It->IsHeatmapVisible()) {
					It->SetHeatmapVisible(false);
					Shown.Add(*It);
				}
			}
			bRendered = bRendered && RenderPixels(*Capture, Width, Height, WithoutHeatmap);
			for (ADensityHeatmap* Heatmap : Shown) {
				Heatmap->SetHeatmapVisible(true);
			}
			if (bRendered) {
				CaptureOverlay::LayChangedOver(Pixels, WithHeatmap, WithoutHeatmap, MinHeatmapChange);
			}
		}
		const CaptureOverlay::FPictureFrame Frame{ AreaCenter - Covered / 2.0, AreaCenter + Covered / 2.0, Width, Height };
		const double MetresPerPixel = AreaSize.Y / CmPerMetre / Width;
		int32 NavmeshPolygonCount = 0;
		if (bShowNavmesh) {
			const TArray<CaptureOverlay::FNavPolygon> Polygons = CaptureOverlay::CollectNavPolygons(World, Frame, ZRangeCm);
			CaptureOverlay::DrawNavmesh(Pixels, Frame, Polygons, CaptureOverlay::CollectLiftLobbies(World, ZRangeCm));
			NavmeshPolygonCount = Polygons.Num();
		}
		// Agents as dots over everything, each coloured as asked; the legend says what each colour is
		TArray<TSharedPtr<FJsonValue>> AgentsLegend;
		int32 AgentDotCount = 0;
		if (DrawsAgentDots(*AgentDrawing) && bAgentsRead) {
			AgentDotCount = DrawAgentDots(Agents, *AgentDrawing, ZRangeCm, Frame, MetresPerPixel, Pixels, AgentsLegend);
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
		Json->SetField(TEXT("metres_per_pixel"), Number(MetresPerPixel));
		Json->SetStringField(TEXT("orientation"), TEXT("top of the image = +X (max_x), right = +Y (max_y)"));
		if (bShowNavmesh) {
			Json->SetNumberField(TEXT("navmesh_polygons"), NavmeshPolygonCount);
			// The colours of CaptureOverlay's tints
			Json->SetStringField(TEXT("navmesh_legend"), TEXT("cyan = walkable navmesh, amber = walkable in another nav area, white dots = lift lobbies; untinted floor isn't walkable"));
		}
		if (DrawsAgentDots(*AgentDrawing)) {
			if (bAgentsRead) {
				Json->SetNumberField(TEXT("agent_dots"), AgentDotCount);
				Json->SetArrayField(TEXT("agents_legend"), AgentsLegend);
			} else {
				Json->SetStringField(TEXT("warning"), TEXT("The crowd couldn't be read at this moment (Mass was processing): agents are drawn as rendered. Capture again for dots."));
			}
		}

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
			"lays the density heatmap (green A to purple F) over the flat colours (what showing it changes in the lit scene), or with lit=true shows it in the lit scene. navmesh=true tints where agents can walk (cyan; "
			"untinted floor isn't walkable: walls' margins, cut-off slopes, gaps) and marks lift lobbies (white dots). z_range [min, max] m shows "
			"one floor: everything wholly above max is left out (put max below the next floor's slab), and the navmesh is drawn only between "
			"the two heights; without it an upper floor's navmesh covers the one below. agents: mesh (default: as rendered, every floor's), "
			"personality (dots in each personality's colour), state (white walking, yellow queuing, blue dwelling, magenta riding a lift, red "
			"retrying after a failed walk), failing (red: last walk failed) or none; dots are this floor's only with z_range, and agents_legend "
			"gives each colour ([{meaning, color}]); refused while the timeline shows the past. exposure: stops brighter for lit=true pictures "
			"(default 7, 0 to 10; the station's floors and walls stay dark lit)."),
		TEXT(R"({"type":"object","properties":{
			"center":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2,"description":"Centre [x,y] in metres."},
			"size":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2,"description":"Area [size along x, size along y] in metres."},
			"resolution":{"type":"integer","minimum":128,"maximum":1024,"description":"Longest side in pixels (default 768)."},
			"heatmap":{"type":"boolean"},
			"lit":{"type":"boolean","description":"Lit scene as in the game instead of flat colours (default false)."},
			"navmesh":{"type":"boolean","description":"Tint the walkable navmesh and mark lift lobbies."},
			"z_range":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2,"description":"[min, max] height in metres: one floor."},
			"agents":{"type":"string","enum":["mesh","personality","state","failing","none"]},
			"exposure":{"type":"number","minimum":0,"maximum":10}
		}})"),
		RunCaptureView);
}
