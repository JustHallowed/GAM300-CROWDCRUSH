#include "CrowdReportStyle.h"
#include "CrowdReportTypes.h"
#include "DensityProbe.h"

namespace CrowdReportStyle {
	FColor GetLOSColor(TCHAR Level) {
		// FruinLOS::GetColor is opaque and grey for anything but A..F, as promised here
		return FruinLOS::GetColor(Level);
	}

	FString GetAreaTypeWord(EFruinAreaType Type) {
		return FString(GetFruinAreaTypeName(Type)).ToLower();
	}

	const TCHAR* GetLOSRating(TCHAR Level) {
		static const TCHAR* const Ratings[CrowdLOSLevelCount] = {
			TEXT("Excellent"), TEXT("Good"), TEXT("Fair"), TEXT("Poor"), TEXT("Very poor"), TEXT("Failing")
		};
		const int32 Index = GetCrowdLOSIndex(Level);
		return Index != INDEX_NONE ? Ratings[Index] : TEXT("");
	}

	const TCHAR* GetLOSDescription(TCHAR Level) {
		static const TCHAR* const Descriptions[CrowdLOSLevelCount] = {
			TEXT("Free circulation; people choose their own speed and path."),
			TEXT("Minor conflicts; speed still freely chosen."),
			TEXT("Speed and passing somewhat restricted; crossing flows meet conflicts."),
			TEXT("Speed restricted for most; frequent conflicts and changes of path."),
			TEXT("Shuffling, intermittent stoppages; reverse and crossing flows very difficult."),
			TEXT("Jammed: flow breaks down, people pressed together.")
		};
		const int32 Index = GetCrowdLOSIndex(Level);
		return Index != INDEX_NONE ? Descriptions[Index] : TEXT("");
	}

	FString FormatTime(double Seconds) {
		// Whole seconds, rounded down (negative counts as 0)
		const int32 Total = int32(FMath::Clamp<int64>(FMath::FloorToInt64(Seconds), 0, MAX_int32));
		const int32 Hours = Total / 3600;
		return Hours > 0 ? FString::Printf(TEXT("%d:%02d:%02d"), Hours, (Total / 60) % 60, Total % 60)
			: FString::Printf(TEXT("%d:%02d"), Total / 60, Total % 60);
	}

	const TCHAR* GetSectionTitle(int32 Number) {
		static const TCHAR* const Titles[] = {
			TEXT("Executive summary"),	// 1
			TEXT("Key performance indicators"),
			TEXT("Overall design assessment"),
			TEXT("Pedestrian density per kind of area"),
			TEXT("Pedestrian density comparison"),	// 5
			TEXT("Bottleneck identification"),
			TEXT("Peak and surge statistics"),
			TEXT("Time scale and elapsed time"),
			TEXT("Pedestrian density over time"),
			TEXT("Peak period analysis"),	// 10
			TEXT("LOS grading system"),
			TEXT("Fruin LOS thresholds by kind of area"),
			TEXT("Evaluation methodology"),
			TEXT("Key findings"),
			TEXT("Areas requiring improvement"),	// 15
			TEXT("Design recommendations"),
			TEXT("Final design assessment"),
			TEXT("Journey times"),
			TEXT("Throughput gates"),	// 19
		};
		return Number >= 1 && Number <= int32(UE_ARRAY_COUNT(Titles)) ? Titles[Number - 1] : TEXT("");
	}

	const TCHAR* GetGalleryTitle() {
		return TEXT("Problem areas");
	}

	const TCHAR* GetNoAreasNote() {
		return TEXT("No areas in this layout: place Density Area objects (walkway, queuing, stairway) or escalators within a heatmap to grade them here.");
	}

	FString GetMethodologyText(const FCrowdReport& Report) {
		// The rate measured from the recording itself, not assumed
		FString Rate;
		if (Report.SampleRate >= 1.f) {
			Rate = FString::Printf(TEXT("about %.0f times a second"), Report.SampleRate);
		} else if (Report.SampleRate > 0.f) {
			Rate = FString::Printf(TEXT("about every %.1f s"), 1.f / Report.SampleRate);
		} else {
			Rate = TEXT("at a single moment");
		}
		FString Text = FString::Printf(TEXT("Every agent's position was recorded %s (%d moments over %s)."), *Rate, Report.SampleCount,
			*FormatTime(Report.GetElapsed()));
		if (Report.Grids.IsEmpty()) {
			Text += TEXT(" There was no density heatmap, so no density was measured.");
		} else {
			Text += FString::Printf(TEXT(" Each recorded moment was measured over each level of each density heatmap (cells of %.1f m) as people per m²,")
				TEXT(" each cell graded by its own kind of area's Fruin table (walkway, stairway or queuing) as the heatmap grades it;")
				TEXT(" a stretch where the worst cell stayed at LOS %c or worse for at least %.0f s (gaps under %.0f s joined) is a problem area."),
				Report.Grids[0].CellSize / 100.f, Report.Params.GetEffectiveCongestionLetter(), Report.Params.MinCongestionSeconds, Report.Params.MergeGapSeconds);
		}
		Text += TEXT(" Levels of service follow Fruin's tables (section 12); journeys and gate crossings are recounted from the recorded paths.");
		return Text;
	}
}
