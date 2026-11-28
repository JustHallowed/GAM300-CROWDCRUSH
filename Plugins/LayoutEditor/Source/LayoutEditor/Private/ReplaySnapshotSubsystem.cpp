#include "ReplaySnapshotSubsystem.h"

#include "CameraFraming.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "CrowdReplaySubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FloorplanUnderlay.h"
#include "ImGuiTextureLifetime.h"
#include "ReplayAgentTrack.h"
#include "ReplayPreviewActor.h"
#include "TextureResource.h"

DEFINE_LOG_CATEGORY_STATIC(LogReplaySnapshot, Log, All);

namespace {
	/** Field of view of the pictures, degrees */
	constexpr float FieldOfView = 70.f;
}

bool UReplaySnapshotSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UReplaySnapshotSubsystem::Deinitialize() {
	if (Capture) {
		Capture->DestroyComponent();
	}
	if (IsValid(Crowd)) {
		Crowd->Destroy();
	}
	Capture = nullptr;
	CaptureTarget = nullptr;
	Crowd = nullptr;
	DropSnapshots();
	Super::Deinitialize();
}

void UReplaySnapshotSubsystem::DropSnapshots() {
	// The timeline's tooltip may have drawn them this frame
	for (const FReplaySnapshot& Snapshot : Snapshots) {
		ImGuiTextureLifetime::ReleaseAfterDrawn(Snapshot.Texture);
	}
	Snapshots.Reset();
	FailedBands.Reset();
}

UTexture2D* UReplaySnapshotSubsystem::FindOrRender(const FReplayTimelineMarker& Marker, TArray<FColor>* OutPixels) {
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	if (!Replay || !Marker.Focus.IsSet() || !Marker.FocusTime.IsSet()) {
		return nullptr;
	}
	const double Time = Marker.FocusTime.GetValue();
	const FVector& Focus = Marker.Focus.GetValue();
	if (Time < Replay->GetStartTime() || Time > Replay->GetEndTime()) {
		return nullptr;	// Trimmed off (or not recorded yet)
	}

	// Pictures of a replaced recording show another run, and its agents may look different
	const uint32 Revision = Replay->GetRecordingRevision();
	if (Revision != CachedRevision) {
		DropSnapshots();
		if (IsValid(Crowd)) {
			Crowd->Destroy();
		}
		Crowd = nullptr;	// EnsureRig makes it again with the new recording's mesh
		CachedRevision = Revision;
	}

	const double Now = FPlatformTime::Seconds();
	int32 Exact = INDEX_NONE;
	FReplaySnapshot* RecentOfBand = nullptr;
	for (int32 Index = 0; Index < Snapshots.Num(); ++Index) {
		FReplaySnapshot& Snapshot = Snapshots[Index];
		if (Snapshot.Time == Time && Snapshot.Focus.Equals(Focus, 1.0)) {
			Snapshot.LastUse = ++UseCount;
			if (!OutPixels) {
				return Snapshot.Texture;
			}
			Exact = Index;	// Its pixels weren't kept: rendered again below
			continue;
		}
		if (Snapshot.BandStart == Marker.Start && (Now - Snapshot.RenderedAt) < LiveBandRefreshSeconds
			&& (!RecentOfBand || Snapshot.RenderedAt > RecentOfBand->RenderedAt)) {
			RecentOfBand = &Snapshot;
		}
	}
	// A live congestion's worst moment and spot move as its peak rises: each move would be a new picture, each waiting
	// for the GPU. Its latest picture will do for a while (not when pixels are asked for: they're of the exact moment).
	if (RecentOfBand && !OutPixels) {
		RecentOfBand->LastUse = ++UseCount;
		return RecentOfBand->Texture;
	}
	// Not tried again every frame after failing
	if (const double* FailedAt = FailedBands.Find(Marker.Start)) {
		if ((Now - *FailedAt) < FailureRetrySeconds) {
			return nullptr;
		}
		FailedBands.Remove(Marker.Start);
	}

	TArray<FColor> Pixels;
	UTexture2D* Texture = Render(Time, Focus, Pixels);
	if (!Texture) {
		FailedBands.Add(Marker.Start, Now);
		return nullptr;
	}
	if (Snapshots.IsValidIndex(Exact)) {
		// The cached moment rendered again for its pixels: the new picture takes its place
		FReplaySnapshot& Snapshot = Snapshots[Exact];
		ImGuiTextureLifetime::ReleaseAfterDrawn(Snapshot.Texture);
		Snapshot.Texture = Texture;
		Snapshot.RenderedAt = Now;
	} else {
		// Full: the least recently used picture goes
		if (Snapshots.Num() >= MaxCached) {
			int32 Oldest = 0;
			for (int32 Index = 1; Index < Snapshots.Num(); ++Index) {
				if (Snapshots[Index].LastUse < Snapshots[Oldest].LastUse) {
					Oldest = Index;
				}
			}
			ImGuiTextureLifetime::ReleaseAfterDrawn(Snapshots[Oldest].Texture);
			Snapshots.RemoveAtSwap(Oldest);
		}
		FReplaySnapshot& Snapshot = Snapshots.AddDefaulted_GetRef();
		Snapshot.Time = Time;
		Snapshot.Focus = Focus;
		Snapshot.BandStart = Marker.Start;
		Snapshot.RenderedAt = Now;
		Snapshot.LastUse = ++UseCount;
		Snapshot.Texture = Texture;
	}
	// Handed to the caller, never kept here
	if (OutPixels) {
		*OutPixels = MoveTemp(Pixels);
	}
	return Texture;
}

bool UReplaySnapshotSubsystem::EnsureRig() {
	UWorld* World = GetWorld();
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(World);
	if (!World || !Replay) {
		return false;
	}
	if (!IsValid(Crowd)) {
		// The recorded crowd in the agents' own look, drawn by scene captures only: never in the player's view
		Crowd = Replay->SpawnPreviewActor(/*bWithPreviewMaterial*/ false);
		if (!Crowd) {
			return false;
		}
		Crowd->ForEachComponent<UPrimitiveComponent>(false, [](UPrimitiveComponent* Primitive) {
			Primitive->SetVisibleInSceneCaptureOnly(true);
		});
	}
	if (!CaptureTarget) {
		// Tone-mapped (LDR) colour as the player sees it; read back into each picture's own texture
		CaptureTarget = NewObject<UTextureRenderTarget2D>(this);
		CaptureTarget->RenderTargetFormat = RTF_RGBA8;
		CaptureTarget->ClearColor = FLinearColor::Black;
		CaptureTarget->InitAutoFormat(Width, Height);
		CaptureTarget->UpdateResourceImmediate(true);
	}
	if (!Capture) {
		Capture = NewObject<USceneCaptureComponent2D>(this);
		Capture->bCaptureEveryFrame = false;
		Capture->bCaptureOnMovement = false;
		// Tone mapped like the player's view, so the picture looks like the game
		Capture->CaptureSource = SCS_FinalColorLDR;
		// Kept between pictures, so the camera cut each picture makes (below) has a view state to reset: a level that turns
		// auto exposure on still gets an exposure settled for the picture, not the previous one's
		Capture->bAlwaysPersistRenderingState = true;
		Capture->FOVAngle = FieldOfView;
		Capture->TextureTarget = CaptureTarget;
		// No editor-only helpers in the picture
		Capture->ShowFlags.SetBillboardSprites(false);
		Capture->ShowFlags.SetSelection(false);
		// Nor the layout editor's selection outline, a post-process material in an unbound volume
		Capture->ShowFlags.SetPostProcessMaterial(false);
		Capture->RegisterComponentWithWorld(World);
	}
	return Capture->IsRegistered();
}

UTexture2D* UReplaySnapshotSubsystem::Render(double Time, const FVector& Focus, TArray<FColor>& OutPixels) {
	UWorld* World = GetWorld();
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(World);
	if (!Replay || !EnsureRig()) {
		return nullptr;
	}

	// The crowd as it was then
	TArray<FReplayAgentAtTime> Agents;
	Replay->GetAgentTrack().GetAgentsAt(Time, Agents);
	TArray<FTransform> Transforms;
	Transforms.Reserve(Agents.Num());
	for (const FReplayAgentAtTime& Agent : Agents) {
		Transforms.Add(FTransform(FRotator(0.0, Agent.Yaw, 0.0), Agent.Location));
	}
	Crowd->ShowAgents(Transforms);

	// From a clear view of the spot, along the player's heading now (the pawn and its gizmo not in the way)
	const FCameraFramingRequest Request = MakePlayerFramingRequest(*World, Focus);
	const FCameraFramingResult View = FrameCameraOn(*World, Request);

	// Left out: anything showing another moment (the live crowd, the scrubbed one, the heatmaps' maps), the floorplan
	// picture (an editing aid, grey over the floor in the report) and the player's own pawn and gizmo
	TArray<AActor*> Hidden;
	Replay->GetCrowdDrawingActors(Hidden, Crowd);
	for (TActorIterator<ADensityHeatmap> It(World); It; ++It) {
		Hidden.Add(*It);
	}
	for (TActorIterator<AFloorplanUnderlay> It(World); It; ++It) {
		Hidden.Add(*It);
	}
	for (const AActor* Ignored : Request.IgnoredActors) {
		Hidden.Add(const_cast<AActor*>(Ignored));
	}
	Capture->HiddenActors.Reset();
	Capture->HiddenActors.Append(Hidden);

	Capture->SetWorldLocationAndRotation(View.Location, View.Rotation);
	// Exposure starts afresh instead of adapting from the last picture, taken elsewhere (only matters where a level's
	// post-process volume turns auto exposure on: the project's default is off)
	Capture->bCameraCutThisFrame = true;
	Capture->CaptureScene();
	++RenderCount;
	UTexture2D* Texture = ReadBack(OutPixels);

	// The crowd's instances are only for this picture (other scene captures, e.g. the layout agent's, mustn't see them)
	Crowd->ShowAgents({});
	return Texture;
}

UTexture2D* UReplaySnapshotSubsystem::ReadBack(TArray<FColor>& Pixels) {
	Pixels.Reset();
	if (FApp::CanEverRender()) {
		// Waits for the GPU to finish the capture
		FTextureRenderTargetResource* Resource = CaptureTarget->GameThread_GetRenderTargetResource();
		if (!Resource || !Resource->ReadPixels(Pixels) || Pixels.Num() != Width * Height) {
			UE_LOG(LogReplaySnapshot, Warning, TEXT("The picture couldn't be read back"));
			return nullptr;
		}
		// Scene captures leave alpha empty: opaque, or ImGui would draw it see-through
		for (FColor& Pixel : Pixels) {
			Pixel.A = 255;
		}
	} else {
		Pixels.Init(FColor::Black, Width * Height);	// No renderer (-nullrhi, e.g. the automation tests)
	}

	// The tone-mapped capture is already display (sRGB) colour
	UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, NAME_None,
		TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FColor)));
	if (!Texture) {
		return nullptr;
	}
	Texture->SRGB = true;
	Texture->UpdateResource();
	return Texture;
}
