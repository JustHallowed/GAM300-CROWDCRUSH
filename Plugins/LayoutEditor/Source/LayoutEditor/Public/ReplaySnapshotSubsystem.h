#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "ReplaySnapshotSubsystem.generated.h"

class AReplayPreviewActor;
class USceneCaptureComponent2D;
class UTexture2D;
class UTextureRenderTarget2D;
struct FReplayTimelineMarker;

/** One cached picture: a recorded moment seen from a clear view of a point */
USTRUCT()
struct FReplaySnapshot {
	GENERATED_BODY()

	double Time = 0.0;
	FVector Focus = FVector::ZeroVector;
	// Start of the marker it was asked for: the band, which a live congestion keeps growing. The throttle and the failure
	// memory key on this alone, not the marker's source: two sources with a band at the same start would share them.
	double BandStart = 0.0;
	double RenderedAt = 0.0;	// Real seconds (FPlatformTime::Seconds)
	uint64 LastUse = 0;	// UReplaySnapshotSubsystem::UseCount when last asked for

	// Only the texture: its pixels aren't kept on the CPU (about 225 KB each). A caller that needs them asks FindOrRender
	// for them and keeps its own copy.
	UPROPERTY()
	TObjectPtr<UTexture2D> Texture;
};

/**
 * Pictures of past moments for the replay timeline, e.g. the worst moment of a congestion shown when hovering its band.
 *
 * A picture is rendered the first time it's asked for and cached (up to MaxCached, least recently used dropped first;
 * all dropped when the recording is replaced). It shows the recorded crowd at the moment (an AReplayPreviewActor visible
 * to scene captures only) in the layout as it is when the picture is taken, from FrameCameraOn's clear view of the point
 * along the player's heading then. The live crowd, the scrubbed crowd, the heatmap overlays and the player's pawn and
 * gizmo are left out; it's a scene capture, so the ImGui panels and any HUD never appear in it. Works in the packaged
 * .exe (runtime scene capture only).
 *
 * The capture is read back into an opaque texture (scene captures leave alpha empty, which ImGui would draw as see-through):
 * that waits for the GPU once per new picture, which is why live bands and failures are throttled (see FindOrRender).
 */
UCLASS()
class LAYOUTEDITOR_API UReplaySnapshotSubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	static constexpr int32 Width = 320;
	static constexpr int32 Height = 180;
	static constexpr int32 MaxCached = 64;

	/**
	 * A band whose moment moved (a live congestion's peak rising) keeps its last picture for this long, real seconds,
	 * instead of being rendered again every time it moves
	 */
	static constexpr double LiveBandRefreshSeconds = 2.0;

	/** A band whose picture couldn't be made isn't tried again for this long, real seconds */
	static constexpr double FailureRetrySeconds = 5.0;

	/**
	 * The picture of Marker's FocusTime at its Focus, rendered now if it isn't cached. A marker whose band (Start) had
	 * a picture rendered less than LiveBandRefreshSeconds ago gets that picture, even if its moment or focus has moved
	 * since. Null if the marker has no focus or moment, the moment isn't in the recording any more (trimmed), or the
	 * picture couldn't be made (then null for that band for FailureRetrySeconds, without trying again).
	 *
	 * OutPixels (e.g. the analysis report's export): also the picture's pixels (Width x Height, opaque BGRA, rows top to
	 * bottom). The cache doesn't keep pixels, so this always renders the exact moment (never a band's recent picture), and
	 * a cached picture of it is rendered again and replaced. The timeline's hover passes none and never pays for it.
	 */
	UTexture2D* FindOrRender(const FReplayTimelineMarker& Marker, TArray<FColor>* OutPixels = nullptr);

	/** Pictures rendered so far (not taken from the cache), for tests */
	int32 GetRenderCount() const { return RenderCount; }

	virtual void Deinitialize() override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** A new picture of the recorded crowd at Time, seen from a clear view of Focus (its pixels in OutPixels); null if it couldn't be made */
	UTexture2D* Render(double Time, const FVector& Focus, TArray<FColor>& OutPixels);

	/** The capture component, its target and the crowd it draws, made the first time (the crowd again for a new recording) */
	bool EnsureRig();

	/** The capture's pixels as an opaque texture (and in OutPixels); null if they couldn't be read */
	UTexture2D* ReadBack(TArray<FColor>& OutPixels);

	/** Drops every picture (released once ImGui can no longer draw them) and the remembered failures */
	void DropSnapshots();

	UPROPERTY()
	TArray<FReplaySnapshot> Snapshots;

	/** The recording the pictures and the crowd's mesh come from (UCrowdReplaySubsystem::GetRecordingRevision) */
	uint32 CachedRevision = 0;

	/** Bands (marker Start) whose picture couldn't be made, and when (real seconds) */
	TMap<double, double> FailedBands;

	UPROPERTY()
	TObjectPtr<USceneCaptureComponent2D> Capture;

	UPROPERTY()
	TObjectPtr<UTextureRenderTarget2D> CaptureTarget;

	UPROPERTY()
	TObjectPtr<AReplayPreviewActor> Crowd;

	int32 RenderCount = 0;

	/** Goes up with every picture asked for: the cache's "least recently used" order (many may be asked for in one frame) */
	uint64 UseCount = 0;
};
