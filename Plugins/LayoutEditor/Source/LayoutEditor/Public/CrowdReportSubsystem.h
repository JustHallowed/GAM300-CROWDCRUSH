#pragma once

#include "CoreMinimal.h"
#include "CrowdReportBuilder.h"
#include "CrowdReportTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdReportSubsystem.generated.h"

class UTexture2D;

/**
 * The pedestrian flow analysis report (CrowdReport) in a world: the glue between the replay recording, the heatmaps'
 * boxes, the replay pictures and the report window (UImGuiSystem::DrawReportWindow, ImGuiReport.cpp).
 *
 * - BuildReport asks for a report of the replay recording (UCrowdReplaySubsystem::GetAgentTrack), measured with one
 *   FDensityProbe per level of each ADensityHeatmap, set up and judged as the heatmap does (FDensityProbe::FromHeatmapLevels,
 *   its Scales; nothing the heatmaps measured is read) and one per Density Area and escalator per level (CrowdReportSources::
 *   MakeAreas); the build is spread over ticks within TickBudgetSeconds. The builder needs the recording unchanged, so a build only begins
 *   once its source (FBuildSource: the recording, the heatmaps' boxes, the gates, the areas) has held still: from one tick to the
 *   next while the game is paused, or for SettleSeconds otherwise. While the simulation runs it waits (IsWaitingToBuild:
 *   the window says to pause). If the source changes during a build, the build stops and, while the window is open,
 *   waits to begin again; closing the window (CloseReport) cancels it. Nothing builds on its own while the window is
 *   closed.
 * - The finished report stays until the next build. Once its source has changed it's stale (IsStale) and the window
 *   offers to build it again. If the recording itself was replaced or cut since (Restart, a loaded replay, Run from
 *   Here), the report's moments aren't in it any more (IsFromCurrentRecording false): no new pictures, no jumps and no
 *   export until it's rebuilt. A recording that only grew is still the same one.
 * - Throughput gates are recounted from the recording at their planes as they are now (geometry only: their own counts
 *   aren't read), so moving one makes the report stale too.
 * - The written sections (FCrowdReportUserText) are the user's: kept across builds and saved per user, one small JSON
 *   file per station or project in GetReportDirectory (GetUserTextFile; never next to the team's layouts), loaded when
 *   the window opens, saved a moment after typing stops and on close.
 * - Pictures: each problem area's replay picture (UReplaySnapshotSubsystem, the worst MaxThumbnails only, kept with their
 *   pixels for the export) and each region's cumulative density grid in Fruin colours (CrowdReportPictures).
 * - ExportHtml writes the report as one HTML page (CrowdReportHtml) with those pictures as PNG and opens it.
 */
UCLASS()
class LAYOUTEDITOR_API UCrowdReportSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	/** Problem areas with a picture (the worst first); the others are listed without one */
	static constexpr int32 MaxThumbnails = 24;

	/** Longest a tick spends building (real seconds) */
	static constexpr double TickBudgetSeconds = 0.004;

	/** Pictures rendered for the gallery in one frame at most: each waits for the GPU */
	static constexpr int32 MaxThumbnailRendersPerFrame = 2;

	/** The written sections are saved this long (real seconds) after the last change */
	static constexpr double UserTextSaveDelay = 2.0;

	/**
	 * Unpaused, a build begins once its source has held still this long (real seconds): longer than the replay's gap
	 * between two samples at the slowest simulation speed, so a running simulation never begins one
	 */
	static constexpr double SettleSeconds = 1.0;

	static UCrowdReportSubsystem* Get(const UWorld* World);

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;

	/** The report is built and read while paused */
	virtual bool IsTickableWhenPaused() const override { return true; }

	// Opening and closing the window

	/** The window opened: loads the written sections, and asks for a build if there's no report or it's stale */
	void OpenReport();

	/** The window closed: cancels a build (running or waiting) and saves the written sections if they changed */
	void CloseReport();

	// Building

	/** There is a recording to build a report from (a non-empty one always builds) */
	bool CanBuild() const;

	/**
	 * Asks for a report of the recording as it is now (a build in progress starts again). It begins once the recording
	 * holds still (see the class comment). False if there's nothing to build from.
	 */
	bool BuildReport();

	bool IsBuilding() const { return bBuilding; }

	/** A build was asked for but waits for the recording to hold still (the simulation is running) */
	bool IsWaitingToBuild() const { return bBuildPending; }

	/** 0..1 while building */
	float GetProgress() const;

	/** A report was built (it may be stale) */
	bool HasReport() const { return bHasReport; }

	/** The last report built (bValid false if nothing was recorded). The written sections are separate: GetUserText. */
	const FCrowdReport& GetReport() const { return Report; }

	/**
	 * Since the report was built: the recording grew, was cut or replaced, or a heatmap's box or a throughput gate was
	 * added, removed, moved or resized
	 */
	bool IsStale() const;

	/**
	 * The report's moments are still in the recording: it's the same recording (no Restart or load since), not cut or
	 * trimmed past the report's end. False without a report. New pictures, jumps and the export need it.
	 */
	bool IsFromCurrentRecording() const;

	// The written sections

	const FCrowdReportUserText& GetUserText() const { return UserText; }

	/** For editing in place; call MarkUserTextChanged after a change */
	FCrowdReportUserText& EditUserText() { return UserText; }

	/** Saves the written sections UserTextSaveDelay after the last change */
	void MarkUserTextChanged();

	/**
	 * The file the written sections are saved in, per user, in GetReportDirectory: <station>_Report.ccreport for a station
	 * (or a level started directly), <project>_<8 hex digits from its layout's path>_Report.ccreport for a project folder
	 * (two may share a name). Never next to the layout: the team's layouts are in git and packaged.
	 */
	FString GetUserTextFile() const;

	/** Saves the written sections now; false (with OutError) if the file couldn't be written, or exists but couldn't be read */
	bool SaveUserText(FString& OutError);

	/** Why the written sections couldn't be loaded (their file isn't readable, so it isn't written over); empty if they could */
	const FString& GetUserTextWarning() const { return UserTextWarning; }

	// Pictures

	/**
	 * The replay picture of ProblemAreas[ProblemIndex]'s worst moment (UReplaySnapshotSubsystem::FindOrRender), kept for
	 * this report. Null for index MaxThumbnails on, while it can't be made, when MaxThumbnailRendersPerFrame pictures
	 * were already rendered this frame (asked again next frame it comes), and for pictures not made yet once the report
	 * isn't from the current recording (IsFromCurrentRecording).
	 */
	UTexture2D* GetProblemThumbnail(int32 ProblemIndex);

	/**
	 * Grids[GridIndex] as a picture (CrowdReportPictures::MakeGridPixels; transparent where nobody was), made once per
	 * report. Null if there's no such grid.
	 */
	UTexture2D* GetGridTexture(int32 GridIndex);

	// Export

	/**
	 * Folder exported reports and the written sections go in: Saved/Reports in the editor, %LOCALAPPDATA%/CrowdCrush/Reports
	 * in the game (as replays)
	 */
	static FString GetReportDirectory();

	/**
	 * Writes the report (with the written sections and every picture, rendering the missing ones now) as one HTML page in
	 * GetReportDirectory, named <station>_<yyyymmdd_hhmmss>.html, and opens it in the browser. Returns its path, or empty
	 * (with OutMessage) if there's no report, it isn't from the current recording, or it couldn't be written.
	 */
	FString ExportHtml(FString& OutMessage);

	/** The written sections as the file's JSON, and back (false if it isn't such a file). Public for tests. */
	static FString UserTextToJson(const FCrowdReportUserText& Text);
	static bool UserTextFromJson(const FString& Json, FCrowdReportUserText& OutText);

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** What a report is built from, to see when it changed: the recording, the heatmaps' set-up, the gates' planes, the areas, the congestion level */
	struct FBuildSource {
		uint32 Revision = 0;
		int32 BaseSample = 0;
		int32 EndSample = 0;
		double EndTime = 0.0;
		/** Each heatmap's box (transform, extent), cell size and set-up revision: the regions' probes */
		uint32 HeatmapsHash = 0;
		/** The throughput gates' places and sizes: the report recounts them where they are now */
		uint32 GatesHash = 0;
		/** The Density Areas' and escalators' boxes, kinds and names (CrowdReportSources::MakeAreas measures them where they are now) */
		uint32 AreasHash = 0;
		/** GetProblemAreaCongestionLevel */
		ECongestionLevel CongestionLevel = ECongestionLevel::E;

		bool operator==(const FBuildSource& Other) const = default;
	};

	/** The source as it is now; unset if there's no replay */
	TOptional<FBuildSource> GetBuildSource() const;

	/** The congestion level problem areas are found at: the timeline's (its red bands), the Crowd Heatmap setting while that's Off */
	ECongestionLevel GetProblemAreaCongestionLevel() const;

	/** A build waits for Source to hold still (see the class comment); a running one stops */
	void RequestBuild(const FBuildSource& Source);

	/** The input for a build: the recording, a region per heatmap level, each throughput gate's plane, the areas (per level),
	 * the parameters, the station's name */
	FCrowdReportInput MakeInput() const;

	/** The open station or project's name, else the level's */
	FString GetStationName() const;

	/** Lets go of the pictures made for the last report */
	void DropPictures();

	/**
	 * ProblemAreas[ProblemIndex]'s picture, rendered with its pixels (UReplaySnapshotSubsystem::FindOrRender), kept in
	 * Thumbnails and ThumbnailPixels. Null if it couldn't be made. No per-frame limit: the callers apply theirs.
	 */
	UTexture2D* RenderThumbnail(int32 ProblemIndex);

	/**
	 * Reads the written sections from GetUserTextFile when it's another file than the one in memory (changes still
	 * waiting are saved to theirs first). Switching to a file that doesn't exist yet starts empty; one that can't be read
	 * is left alone (GetUserTextWarning).
	 */
	void LoadUserText();

	FCrowdReportBuilder Builder;
	bool bBuilding = false;
	FBuildSource BuildingFrom;

	/** A build asked for, waiting for PendingSource to hold still (unchanged since PendingSince, real seconds) */
	bool bBuildPending = false;
	FBuildSource PendingSource;
	double PendingSince = 0.0;

	/** Between OpenReport and CloseReport: only then does a build stopped by a change wait to begin again */
	bool bWindowOpen = false;

	FCrowdReport Report;
	bool bHasReport = false;
	FBuildSource BuiltFrom;

	FCrowdReportUserText UserText;
	/** The file UserText was loaded from (or will be saved to); empty until the window first opens */
	FString UserTextFile;
	/** UserTextFile exists but couldn't be read: it isn't written over (SaveUserText fails) */
	bool bUserTextFileUnreadable = false;
	FString UserTextWarning;
	bool bUserTextDirty = false;
	double UserTextChangedAt = 0.0;

	/** Problem area index -> its picture, and the picture's pixels for the export */
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UTexture2D>> Thumbnails;
	TMap<int32, TArray<FColor>> ThumbnailPixels;

	/** Grid index -> its picture; null entries not made yet */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> GridTextures;

	/** Pictures rendered in frame ThumbnailFrame (GFrameCounter) */
	uint64 ThumbnailFrame = 0;
	int32 ThumbnailRendersThisFrame = 0;
};
