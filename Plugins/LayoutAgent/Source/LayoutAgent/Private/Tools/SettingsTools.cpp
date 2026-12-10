// heatmap_settings, navmesh_settings
#include "AgentTools.h"

#include "AI/NavigationSystemBase.h"
#include "DensityHeatmapTypes.h"
#include "Engine/World.h"
#include "FruinScale.h"
#include "HeatmapLayoutSubsystem.h"
#include "NavigationSystem.h"
#include "NavRefinementSubsystem.h"

using namespace AgentTools;

namespace {
	// The levels of service with a table entry of their own (A starts at 0), in FFruinScale's order
	const TCHAR* const LevelLetters[] = { TEXT("B"), TEXT("C"), TEXT("D"), TEXT("E"), TEXT("F") };
	static_assert(int32(UE_ARRAY_COUNT(LevelLetters)) == FFruinScale::NumThresholds, "A letter for each of FFruinScale's thresholds");

	// The largest tolerance the panel offers, in metres
	constexpr double MaxToleranceMetres = FNavRefinementSettings::MaxTolerance / CmPerMetre;

	TSharedRef<FJsonObject> DescribeHeatmapSettings(const UHeatmapLayoutSubsystem& Heatmaps) {
		const FDensityHeatmapSettings& Settings = Heatmaps.GetSettings();
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		TSharedRef<FJsonObject> Tables = MakeShared<FJsonObject>();
		for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
			const FFruinScale& Scale = Settings.Scales.Get(EFruinAreaType(Type));
			TSharedRef<FJsonObject> Table = MakeShared<FJsonObject>();
			for (int32 Index = 0; Index < FFruinScale::NumThresholds; ++Index) {
				Table->SetField(LevelLetters[Index], Number(Scale.GetThreshold(Index), 2));
			}
			Tables->SetObjectField(FString(GetFruinAreaTypeName(EFruinAreaType(Type))).ToLower(), Table);
		}
		Json->SetObjectField(TEXT("tables"), Tables);

		TArray<TSharedPtr<FJsonValue>> Levels;
		for (const FHeatmapLevel& Level : Settings.Levels) {
			TSharedRef<FJsonObject> LevelJson = MakeShared<FJsonObject>();
			LevelJson->SetStringField(TEXT("name"), Level.Name);
			LevelJson->SetField(TEXT("floor_z"), Number(Level.FloorZ / CmPerMetre, 2));
			LevelJson->SetBoolField(TEXT("visible"), Level.bVisible);
			Levels.Add(MakeShared<FJsonValueObject>(LevelJson));
		}
		Json->SetArrayField(TEXT("levels"), Levels);
		Json->SetBoolField(TEXT("auto_levels"), Heatmaps.AreLevelsAuto());
		Json->SetStringField(TEXT("color_scale"), Settings.ColorScale == EHeatmapColorScale::FruinLOS ? TEXT("fruin_los") : TEXT("gradient"));
		Json->SetField(TEXT("max_density"), Number(Settings.MaxDensity, 2));
		Json->SetStringField(TEXT("mode"), Settings.Mode == EHeatmapMode::Live ? TEXT("live") : TEXT("cumulative"));
		Json->SetField(TEXT("smoothing_time"), Number(Settings.SmoothingTime, 2));
		Json->SetField(TEXT("cell_size"), Number(Settings.CellSize / CmPerMetre, 2));
		return Json;
	}

	// Reads a number field into Out (kept when absent). False with OutError if it isn't a number
	bool ReadNumberInto(const FJsonObject& Args, const TCHAR* Field, float& Out, FString& OutError, double Scale = 1.0) {
		if (!Args.HasField(Field)) {
			return true;
		}
		double Value = 0.0;
		if (!Args.TryGetNumberField(Field, Value) || !FMath::IsFinite(Value)) {
			OutError = FString::Printf(TEXT("'%s' must be a number."), Field);
			return false;
		}
		Out = float(Value * Scale);
		return true;
	}

	// The tables field ({walkway: {B..F}, ...}, any of them) onto Scales
	bool ReadTables(const FJsonObject& Args, FFruinScales& Scales, FString& OutError) {
		const TSharedPtr<FJsonObject>* Tables = nullptr;
		if (!Args.HasField(TEXT("tables"))) {
			return true;
		}
		if (!Args.TryGetObjectField(TEXT("tables"), Tables)) {
			OutError = TEXT("'tables' must be an object: {walkway|stairway|queuing: {B, C, D, E, F}}.");
			return false;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*Tables)->Values) {
			const TOptional<EFruinAreaType> Type = FindFruinAreaType(Entry.Key);
			const TSharedPtr<FJsonObject>* Table = nullptr;
			if (!Type || !Entry.Value || !Entry.Value->TryGetObject(Table)) {
				OutError = FString::Printf(TEXT("'tables.%s': give walkway, stairway or queuing, each an object of B to F (people/m2)."), *Entry.Key);
				return false;
			}
			FFruinScale& Scale = Scales.Get(*Type);
			for (int32 Index = 0; Index < FFruinScale::NumThresholds; ++Index) {
				if (!ReadNumberInto(**Table, LevelLetters[Index], *Scale.GetThreshold(Index), OutError)) {
					return false;
				}
			}
		}
		return true;
	}

	// The levels field ([{name, floor_z, visible}]) as the new levels
	bool ReadLevels(const FJsonObject& Args, TArray<FHeatmapLevel>& Levels, FString& OutError) {
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Args.HasField(TEXT("levels"))) {
			return true;
		}
		if (!Args.TryGetArrayField(TEXT("levels"), Values)) {
			OutError = TEXT("'levels' must be an array of {name, floor_z, visible}.");
			return false;
		}
		Levels.Reset();
		for (const TSharedPtr<FJsonValue>& Value : *Values) {
			const TSharedPtr<FJsonObject>* LevelJson = nullptr;
			double FloorZ = 0.0;
			if (!Value || !Value->TryGetObject(LevelJson) || !(*LevelJson)->TryGetNumberField(TEXT("floor_z"), FloorZ) || !FMath::IsFinite(FloorZ)) {
				OutError = TEXT("Each level needs floor_z (metres); name and visible are optional.");
				return false;
			}
			FHeatmapLevel& Level = Levels.AddDefaulted_GetRef();
			Level.FloorZ = float(FloorZ * CmPerMetre);
			if (!(*LevelJson)->TryGetStringField(TEXT("name"), Level.Name)) {
				Level.Name = FString::Printf(TEXT("Level %d"), Levels.Num());
			}
			(*LevelJson)->TryGetBoolField(TEXT("visible"), Level.bVisible);
		}
		return true;
	}

	void RunHeatmapSettings(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		UHeatmapLayoutSubsystem* Heatmaps = World.GetSubsystem<UHeatmapLayoutSubsystem>();
		if (!Heatmaps) {
			Done(FLayoutAgentToolResult::Error(TEXT("This level has no heatmap settings.")));
			return;
		}
		bool bDetectLevels = false;
		Args.TryGetBoolField(TEXT("detect_levels"), bDetectLevels);
		if (bDetectLevels && Args.HasField(TEXT("levels"))) {
			Done(FLayoutAgentToolResult::Error(TEXT("Give either 'levels' or 'detect_levels', not both.")));
			return;
		}

		// Read everything before anything changes: a bad field changes nothing
		FDensityHeatmapSettings Settings = Heatmaps->GetSettings();
		FString Error;
		FString ColorScaleName;
		if (Args.TryGetStringField(TEXT("color_scale"), ColorScaleName)) {
			if (!ColorScaleName.Equals(TEXT("fruin_los"), ESearchCase::IgnoreCase) && !ColorScaleName.Equals(TEXT("gradient"), ESearchCase::IgnoreCase)) {
				Done(FLayoutAgentToolResult::Error(TEXT("'color_scale' must be fruin_los or gradient.")));
				return;
			}
			Settings.ColorScale = ColorScaleName.Equals(TEXT("gradient"), ESearchCase::IgnoreCase) ? EHeatmapColorScale::Gradient : EHeatmapColorScale::FruinLOS;
		}
		FString ModeName;
		if (Args.TryGetStringField(TEXT("mode"), ModeName)) {
			if (!ModeName.Equals(TEXT("live"), ESearchCase::IgnoreCase) && !ModeName.Equals(TEXT("cumulative"), ESearchCase::IgnoreCase)) {
				Done(FLayoutAgentToolResult::Error(TEXT("'mode' must be live or cumulative.")));
				return;
			}
			Settings.Mode = ModeName.Equals(TEXT("cumulative"), ESearchCase::IgnoreCase) ? EHeatmapMode::Cumulative : EHeatmapMode::Live;
		}
		if (!ReadNumberInto(Args, TEXT("max_density"), Settings.MaxDensity, Error) || !ReadNumberInto(Args, TEXT("smoothing_time"), Settings.SmoothingTime, Error)
			|| !ReadNumberInto(Args, TEXT("cell_size"), Settings.CellSize, Error, CmPerMetre) || !ReadTables(Args, Settings.Scales, Error)
			|| !ReadLevels(Args, Settings.Levels, Error)) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}

		// Made valid (clamped, tables in order) by SetSettings; levels changed here count as set by hand
		if (!(Settings == Heatmaps->GetSettings())) {
			Heatmaps->SetSettings(Settings);
		}
		const bool bDetectFailed = bDetectLevels && !Heatmaps->DetectLevels();
		bool bShowAreas = false;
		if (Args.TryGetBoolField(TEXT("show_areas"), bShowAreas)) {
			Heatmaps->SetShowAreas(bShowAreas);
		}
		TSharedRef<FJsonObject> Result = DescribeHeatmapSettings(*Heatmaps);
		if (bDetectFailed) {
			Result->SetStringField(TEXT("warning"), TEXT("No level was found: the navmesh has no flat area big enough (or isn't built yet). The levels are as they were."));
		}
		Done(FLayoutAgentToolResult::Ok(Result));
	}

	TSharedRef<FJsonObject> DescribeNavmeshSettings(UWorld& World, const UNavRefinementSubsystem& Refinement) {
		const FNavRefinementSettings Settings = Refinement.GetSettings();
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetField(TEXT("max_slope"), Number(Settings.MaxSlopeDegrees, 1));
		Json->SetField(TEXT("generated_slope"), Number(Refinement.GetGeneratedSlope(), 1));
		Json->SetField(TEXT("default_tolerance"), Number(Settings.DefaultTolerance / CmPerMetre, 2));
		TSharedRef<FJsonObject> Categories = MakeShared<FJsonObject>();
		for (const TPair<FName, float>& Entry : Settings.CategoryTolerance) {
			Categories->SetField(Entry.Key.ToString(), Number(Entry.Value / CmPerMetre, 2));
		}
		Json->SetObjectField(TEXT("category_tolerances"), Categories);
		TArray<FString> Names;
		for (const FName Category : Refinement.GetObstacleCategories()) {
			Names.Add(Category.ToString());
		}
		Json->SetArrayField(TEXT("categories"), ToJson(Names));
		UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
		Json->SetBoolField(TEXT("building"), IsNavmeshRebuilding(NavSys));
		return Json;
	}

	void RunNavmeshSettings(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		UNavRefinementSubsystem* Refinement = World.GetSubsystem<UNavRefinementSubsystem>();
		if (!Refinement) {
			Done(FLayoutAgentToolResult::Error(TEXT("This level has no navmesh refinement.")));
			return;
		}

		// Read everything before anything changes: a bad field changes nothing
		FNavRefinementSettings Settings = Refinement->GetSettings();
		FString Error;
		if (!ReadNumberInto(Args, TEXT("max_slope"), Settings.MaxSlopeDegrees, Error)
			|| !ReadNumberInto(Args, TEXT("default_tolerance"), Settings.DefaultTolerance, Error, CmPerMetre)) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}
		// What's given, as the panel offers it: a slope up to what the navmesh was generated with, tolerances up to its most.
		// Only what's given: a read with no arguments mustn't apply anything
		if (Args.HasField(TEXT("max_slope"))) {
			Settings.MaxSlopeDegrees = FMath::Clamp(Settings.MaxSlopeDegrees, 0.f, Refinement->GetGeneratedSlope());
		}
		if (Args.HasField(TEXT("default_tolerance"))) {
			Settings.DefaultTolerance = FMath::Clamp(Settings.DefaultTolerance, 0.f, FNavRefinementSettings::MaxTolerance);
		}
		bool bClearCategories = false;
		if (Args.TryGetBoolField(TEXT("clear_category_tolerances"), bClearCategories) && bClearCategories) {
			Settings.CategoryTolerance.Reset();
		}
		if (Args.HasField(TEXT("category_tolerances"))) {
			const TSharedPtr<FJsonObject>* Categories = nullptr;
			if (!Args.TryGetObjectField(TEXT("category_tolerances"), Categories)) {
				Done(FLayoutAgentToolResult::Error(TEXT("'category_tolerances' must be an object: {category: metres}.")));
				return;
			}
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*Categories)->Values) {
				double Metres = 0.0;
				if (!Entry.Value || !Entry.Value->TryGetNumber(Metres) || !FMath::IsFinite(Metres)) {
					Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("'category_tolerances.%s' must be a number (metres)."), *Entry.Key)));
					return;
				}
				Settings.CategoryTolerance.Add(FName(*Entry.Key), float(FMath::Clamp(Metres, 0.0, MaxToleranceMetres) * CmPerMetre));
			}
		}
		// One Apply, as the panel's button: the boxes change together, so the navmesh rebuilds their tiles together
		if (Settings != Refinement->GetSettings()) {
			Refinement->ApplySettings(Settings);
		}
		Done(FLayoutAgentToolResult::Ok(DescribeNavmeshSettings(World, *Refinement)));
	}
}

void AgentTools::RegisterSettingsTools(FMcpServer& Server) {
	AddLayoutTool(Server, TEXT("heatmap_settings"), *FString::Printf(
		TEXT("Reads or changes the density heatmap's settings (View > Heatmap), saved with the layout. With no arguments, reads them. "
			"tables: the Fruin tables, the density (people/m2) each level of service B-F starts at, per kind of area (walkway, "
			"stairway, queuing; any of them, any letters; kept in order). levels: the station's floors [{name, floor_z m, visible}] "
			"(replaces them all; each gets its own grid between the halfway heights; [] = one level over everything; setting them "
			"turns off finding them in the navmesh), or detect_levels: true to find them in the navmesh again. color_scale "
			"fruin_los/gradient, max_density (gradient's full red, people/m2), mode live/cumulative, smoothing_time s (live), "
			"cell_size m (%g-%g). show_areas draws each level as a plane across the heatmap. Values are clamped as in the panel. "
			"Not undoable (as in the panel). Returns the settings."), FDensityHeatmapSettings::MinCellSize / CmPerMetre, FDensityHeatmapSettings::MaxCellSize / CmPerMetre),
		TEXT(R"({"type":"object","properties":{
			"tables":{"type":"object","description":"{walkway|stairway|queuing: {B, C, D, E, F}} in people/m2.","additionalProperties":{"type":"object","properties":{
				"B":{"type":"number"},"C":{"type":"number"},"D":{"type":"number"},"E":{"type":"number"},"F":{"type":"number"}}}},
			"levels":{"type":"array","items":{"type":"object","required":["floor_z"],"properties":{
				"name":{"type":"string"},"floor_z":{"type":"number"},"visible":{"type":"boolean"}}}},
			"detect_levels":{"type":"boolean"},
			"color_scale":{"type":"string","enum":["fruin_los","gradient"]},
			"max_density":{"type":"number"},
			"mode":{"type":"string","enum":["live","cumulative"]},
			"smoothing_time":{"type":"number"},
			"cell_size":{"type":"number"},
			"show_areas":{"type":"boolean"}
		}})"),
		RunHeatmapSettings);

	AddLayoutTool(Server, TEXT("navmesh_settings"), *FString::Printf(
		TEXT("Reads or changes what the navmesh lets agents walk (Navmesh refinement panel): max_slope degrees (steeper slopes are "
			"blocked; at most generated_slope, what the navmesh was made with), default_tolerance m (how far agents keep from "
			"obstacles, 0-%g), category_tolerances {category: m} for kinds of obstacle (e.g. Wall, Pillar; categories lists those in "
			"the layout; merged into the current ones), clear_category_tolerances: true drops them first. The tolerances apply only to "
			"obstacles registered with the refinement, and no layout object registers yet (categories is empty): for now only max_slope "
			"changes anything. Applied at once, as the panel's Apply: the navmesh rebuilds (building is true until it's done; agents re-plan after). Not saved with the layout "
			"and not undoable (as in the panel). With no arguments, reads them."), MaxToleranceMetres),
		*FString::Printf(TEXT(R"({"type":"object","properties":{
			"max_slope":{"type":"number","minimum":0,"maximum":90},
			"default_tolerance":{"type":"number","minimum":0,"maximum":%g},
			"category_tolerances":{"type":"object","additionalProperties":{"type":"number"}},
			"clear_category_tolerances":{"type":"boolean"}
		}})"), MaxToleranceMetres),
		RunNavmeshSettings);
}
