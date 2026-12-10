// import_floorplan
#include "AgentTools.h"

#include "CrowdReplaySubsystem.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "Misc/Paths.h"
#include "SiteImportSubsystem.h"
#include "SpawnerWaypoint.h"

using namespace AgentTools;

namespace {
	const TCHAR* GetFindingStateName(ESiteImportFindingState State) {
		switch (State) {
		case ESiteImportFindingState::Ok: return TEXT("ok");
		case ESiteImportFindingState::Check: return TEXT("check");
		case ESiteImportFindingState::Missing: return TEXT("missing");
		}
		return TEXT("ok");
	}

	// What would put a finding right, as the panel's Fix opens it: floor_height and floor_shift the agent can (set_floor,
	// line_up_floors), areas and levels only by setting up again (set_up), layers and units only in the panel
	const TCHAR* GetFixName(ESiteImportFix Fix) {
		switch (Fix) {
		case ESiteImportFix::None: return TEXT("none");
		case ESiteImportFix::Areas: return TEXT("areas");
		case ESiteImportFix::Levels: return TEXT("levels");
		case ESiteImportFix::FloorHeight: return TEXT("floor_height");
		case ESiteImportFix::FloorShift: return TEXT("floor_shift");
		case ESiteImportFix::Layers: return TEXT("layers");
		case ESiteImportFix::Units: return TEXT("units");
		}
		return TEXT("none");
	}

	/**
	 * Everything the Simple view shows: the floorplan, its areas (floors and side views), what was found, what it will make
	 * (the preview: UpdatePreview first, or it may be one change behind)
	 */
	TSharedRef<FJsonObject> DescribeImport(const USiteImportSubsystem& Importer) {
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetBoolField(TEXT("open"), Importer.HasFloorplan());
		Json->SetNumberField(TEXT("generated_count"), Importer.GetGeneratedCount());
		if (!Importer.HasFloorplan()) {
			return Json;
		}
		Json->SetStringField(TEXT("name"), Importer.GetFloorplanName());
		Json->SetBoolField(TEXT("is_drawing"), Importer.IsDrawing());
		if (!Importer.IsDrawing()) {
			// A picture's scale and wall angle (a drawing's come from its units and lines)
			Json->SetField(TEXT("metres_per_pixel"), Number(Importer.GetSettings().MetresPerPixel, 5));
			Json->SetField(TEXT("wall_angle"), Number(Importer.GetSettings().WallAngle, 1));
		}

		TArray<TSharedPtr<FJsonValue>> Areas;
		const TArray<FImportArea>& ImportAreas = Importer.GetAreas();
		for (int32 Index = 0; Index < ImportAreas.Num(); ++Index) {
			const FImportArea& Area = ImportAreas[Index];
			TSharedRef<FJsonObject> AreaJson = MakeShared<FJsonObject>();
			AreaJson->SetNumberField(TEXT("index"), Index);
			AreaJson->SetStringField(TEXT("name"), Area.Name);
			AreaJson->SetStringField(TEXT("kind"), Area.Kind == EImportAreaKind::Top ? TEXT("floor") : TEXT("side_view"));
			if (Area.Kind == EImportAreaKind::Top) {
				AreaJson->SetBoolField(TEXT("main"), Index == Importer.GetImportArea());
				AreaJson->SetField(TEXT("height"), Number(Area.FloorHeight, 2));
				AreaJson->SetArrayField(TEXT("shift"), ToJson(Area.Shift));
			} else {
				AreaJson->SetNumberField(TEXT("levels"), Area.SectionLevels.Num());
			}
			Areas.Add(MakeShared<FJsonValueObject>(AreaJson));
		}
		Json->SetArrayField(TEXT("areas"), Areas);

		TArray<TSharedPtr<FJsonValue>> Findings;
		for (const FSiteImportFinding& Finding : Importer.GetSetUpFindings()) {
			TSharedRef<FJsonObject> FindingJson = MakeShared<FJsonObject>();
			FindingJson->SetStringField(TEXT("state"), GetFindingStateName(Finding.State));
			FindingJson->SetStringField(TEXT("text"), Finding.Text);
			// A finding that is fine has nothing to fix (the panel still offers a way to its control)
			if (Finding.Fix != ESiteImportFix::None && Finding.State != ESiteImportFindingState::Ok) {
				FindingJson->SetStringField(TEXT("fix"), GetFixName(Finding.Fix));
			}
			if (Finding.AreaIndex != INDEX_NONE) {
				FindingJson->SetNumberField(TEXT("area_index"), Finding.AreaIndex);
			}
			Findings.Add(MakeShared<FJsonValueObject>(FindingJson));
		}
		Json->SetArrayField(TEXT("findings"), Findings);

		// What Generate would make now
		TSharedRef<FJsonObject> Preview = MakeShared<FJsonObject>();
		Preview->SetBoolField(TEXT("ok"), Importer.IsPreviewOk());
		if (Importer.IsPreviewOk()) {
			Preview->SetStringField(TEXT("makes"), Importer.GetPreviewCountsText());
			TArray<TSharedPtr<FJsonValue>> Floors;
			for (const FSiteImportFloor& Floor : Importer.GetPreviewFloors()) {
				TSharedRef<FJsonObject> FloorJson = MakeShared<FJsonObject>();
				FloorJson->SetStringField(TEXT("name"), Floor.Name);
				FloorJson->SetField(TEXT("height"), Number(Floor.FloorHeight, 2));
				FloorJson->SetNumberField(TEXT("walls"), Floor.WallCount);
				FloorJson->SetNumberField(TEXT("slabs"), Floor.SlabCount);
				FloorJson->SetNumberField(TEXT("objects"), Floor.ObjectCounts.GetTotal());
				FloorJson->SetNumberField(TEXT("spawners"), Floor.SpawnerCount);
				FloorJson->SetNumberField(TEXT("waypoints"), Floor.WaypointCount);
				Floors.Add(MakeShared<FJsonValueObject>(FloorJson));
			}
			Preview->SetArrayField(TEXT("floors"), Floors);
		} else {
			Preview->SetStringField(TEXT("message"), Importer.GetPreviewMessage());
		}
		Json->SetObjectField(TEXT("preview"), Preview);
		return Json;
	}

	/** The generated spawners with no walk step yet: what configure_spawner has to give steps to */
	TArray<FString> GetSpawnersWithoutSteps(const USiteImportSubsystem& Importer) {
		TArray<FString> Names;
		for (const ASpawnerWaypoint* Spawner : Importer.GetGeneratedSpawners()) {
			if (!USiteImportSubsystem::HasWalkStep(*Spawner)) {
				Names.Add(Spawner->GetWaypointName());
			}
		}
		return Names;
	}

	/** A picture's scale from metres_per_pixel (clamped as the panel does). False with OutError for a drawing or a bad number */
	bool SetPictureScale(USiteImportSubsystem& Importer, const FJsonObject& Args, FString& OutError) {
		double MetresPerPixel = 0.0;
		if (!Importer.HasFloorplan() || Importer.IsDrawing()) {
			OutError = TEXT("'metres_per_pixel' is a picture's scale: a drawing's comes from its units.");
			return false;
		}
		if (!Args.TryGetNumberField(TEXT("metres_per_pixel"), MetresPerPixel) || !FMath::IsFinite(MetresPerPixel) || MetresPerPixel <= 0.0) {
			OutError = TEXT("'metres_per_pixel' must be a positive number: how many metres one pixel of the picture is.");
			return false;
		}
		FFloorplanSettings Settings = Importer.GetSettings();
		Settings.MetresPerPixel = FMath::Clamp(MetresPerPixel, USiteImportSubsystem::MinMetresPerPixel, USiteImportSubsystem::MaxMetresPerPixel);
		Importer.SetSettings(Settings);
		return true;
	}

	void RunImportFloorplan(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		USiteImportSubsystem* Importer = World.GetSubsystem<USiteImportSubsystem>();
		if (!Importer) {
			Done(FLayoutAgentToolResult::Error(TEXT("This level has no floorplan importer.")));
			return;
		}
		FString Action = TEXT("status");
		Args.TryGetStringField(TEXT("action"), Action);
		FString Message;

		if (Action == TEXT("open")) {
			FString Path;
			if (!Args.TryGetStringField(TEXT("path"), Path) || Path.IsEmpty()) {
				Done(FLayoutAgentToolResult::Error(TEXT("'open' needs a path: a .dxf drawing or a .png/.jpg/.bmp picture.")));
				return;
			}
			// A bare name or relative path is in the team's Floorplans folder, where the panel's Open dialog starts
			if (FPaths::IsRelative(Path)) {
				Path = FPaths::Combine(USiteImportSubsystem::GetFloorplanDirectory(), Path);
			}
			if (!Importer->LoadFloorplan(Path, Message)) {
				Done(FLayoutAgentToolResult::Error(Message));
				return;
			}
			// As the panel does on opening: a drawing's areas, floors, levels and main floor found by themselves (the Simple
			// view); a picture's wall angle measured (a plan drawn at an angle would give staircase walls)
			if (Importer->IsDrawing()) {
				Importer->AutoSetUp();
			} else {
				FFloorplanSettings Settings = Importer->GetSettings();
				Settings.WallAngle = Importer->DetectWallAngle();
				Importer->SetSettings(Settings);
			}
			if (Args.HasField(TEXT("metres_per_pixel")) && !SetPictureScale(*Importer, Args, Message)) {
				Done(FLayoutAgentToolResult::Error(Message));
				return;
			}
		} else if (Action == TEXT("set_scale")) {
			if (!SetPictureScale(*Importer, Args, Message)) {
				Done(FLayoutAgentToolResult::Error(Message));
				return;
			}
		} else if (Action == TEXT("set_up")) {
			if (!Importer->AutoSetUp()) {
				Done(FLayoutAgentToolResult::Error(TEXT("Only an open DXF drawing can be set up by itself.")));
				return;
			}
		} else if (Action == TEXT("set_floor")) {
			double IndexNumber = -1.0;
			const bool bWholeNumber = Args.TryGetNumberField(TEXT("index"), IndexNumber) && IndexNumber == FMath::FloorToDouble(IndexNumber);
			const int32 AreaIndex = bWholeNumber ? int32(IndexNumber) : INDEX_NONE;
			if (!Importer->GetAreas().IsValidIndex(AreaIndex) || Importer->GetAreas()[AreaIndex].Kind != EImportAreaKind::Top) {
				Done(FLayoutAgentToolResult::Error(TEXT("'set_floor' needs index: a floor's index in areas (kind floor).")));
				return;
			}
			double Height = 0.0;
			FVector2D Shift;
			FString Error;
			const bool bHeight = Args.TryGetNumberField(TEXT("height"), Height);
			const bool bShift = ReadVector2D(Args, TEXT("shift"), Shift, Error);
			if (!Error.IsEmpty() || (!bHeight && !bShift)) {
				Done(FLayoutAgentToolResult::Error(Error.IsEmpty() ? TEXT("'set_floor' needs height (m) or shift [right, up] (m).") : Error));
				return;
			}
			if (bHeight) {
				Importer->SetFloorHeight(AreaIndex, Height);	// Unlinks it from a section level, as typing it does
			}
			if (bShift) {
				Importer->SetFloorShift(AreaIndex, Shift);
			}
		} else if (Action == TEXT("line_up_floors")) {
			Importer->LineUpFloors(&Message);
		} else if (Action == TEXT("generate") || Action == TEXT("clear")) {
			// Not while the timeline shows the past, as the panel's buttons: a seek would undo it
			if (const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World); Replay && Replay->IsScrubbing()) {
				Done(FLayoutAgentToolResult::Error(TEXT("The replay timeline shows the past: go back to Live (simulation play) first.")));
				return;
			}
			// Generate replaces, and Clear deletes, objects the gizmo may be on
			ReleaseEditorSelection(World);
			if (Action == TEXT("clear")) {
				Message = FString::Printf(TEXT("Removed %d generated walls, slabs and objects"), Importer->ClearGenerated());
			} else {
				Importer->UpdatePreview(/*bNow*/ true);	// What Generate places is what was previewed
				if (!Importer->Generate(Message)) {
					Done(FLayoutAgentToolResult::Error(Message));
					return;
				}
			}
		} else if (Action != TEXT("status")) {
			Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("Unknown action '%s'."), *Action)));
			return;
		}

		// The panel's preview waits 0.3 s after a change: worked out here at once
		Importer->UpdatePreview(/*bNow*/ true);
		TSharedRef<FJsonObject> Result = DescribeImport(*Importer);
		if (!Message.IsEmpty()) {
			Result->SetStringField(TEXT("message"), Message);
		}
		if (Action == TEXT("generate")) {
			Result->SetArrayField(TEXT("spawners_without_steps"), ToJson(GetSpawnersWithoutSteps(*Importer)));
			// After fit_floor the default platform covers the layout as it was: a drawing that reaches past it needs fitting again
			if (IsLayoutPastDefaultPlatform(Layout)) {
				Result->SetStringField(TEXT("floor_warning"), TEXT("The layout now reaches past the level's default floor: call fit_floor so it covers it again."));
			}
		}
		Done(FLayoutAgentToolResult::Ok(Result));
	}
}

void AgentTools::RegisterFloorplanTools(FMcpServer& Server) {
	AddLayoutTool(Server, TEXT("import_floorplan"),
		TEXT("Builds the layout from a floorplan (File > Import floorplan, its Simple view). action: "
			"open (path: a .dxf drawing, best, or a .png/.jpg/.bmp picture; relative paths are in the project's Floorplans folder, "
			"e.g. PunggolCoast.dxf; a drawing is set up by itself: its views as floors and side views, heights from the sections, the "
			"floors lined up, the lowest the main one at 0 m; a picture gets its wall angle measured, and needs its scale: "
			"metres_per_pixel here or with set_scale, else 0.05 m a pixel); status (the default); set_scale (a picture's "
			"metres_per_pixel); set_up (set a drawing up by itself again, "
			"replacing the areas); set_floor (index of a floor in areas, height m and/or shift [right, up] m: where its plan really is "
			"from where it's drawn); line_up_floors (by grid labels or escalators drawn on both plans); generate (places the walls, "
			"floors, barriers, boxes, pillars, gantries, escalators, stairs, spawners and waypoints it found: one undo step; again "
			"replaces what it made before, keeping the spawners' settings and steps by name; floor_warning when the layout now reaches "
			"past the level's default floor: call fit_floor again); clear (removes what it made: one undo "
			"step). Every action returns the status: areas (floors: index, name, main, height, shift; side views: their levels), "
			"findings (state ok/check/missing, text, fix, area_index), preview (what generate would make, per floor) and "
			"generated_count. Read the findings before generate: fix floor_height and floor_shift with set_floor (or line_up_floors), "
			"areas and levels by set_up; layers and units can only be fixed in the panel (Import floorplan > All settings): tell the "
			"user. Spawners come with no steps "
			"(spawners_without_steps): give them steps with configure_spawner. Walls are hand-editable afterwards like any others."),
		TEXT(R"({"type":"object","properties":{
			"action":{"type":"string","enum":["status","open","set_scale","set_up","set_floor","line_up_floors","generate","clear"]},
			"path":{"type":"string","description":"open: the floorplan file, absolute or relative to the project's Floorplans folder."},
			"metres_per_pixel":{"type":"number","description":"open, set_scale: a picture's scale, metres per pixel."},
			"index":{"type":"integer","description":"set_floor: the floor's index in areas."},
			"height":{"type":"number","description":"set_floor: its walking surface's height, m."},
			"shift":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2,"description":"set_floor: [right, up] m from where it's drawn."}
		}})"),
		RunImportFloorplan);
}
