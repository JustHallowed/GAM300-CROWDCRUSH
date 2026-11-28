using UnrealBuildTool;

public class LayoutEditor : ModuleRules
{
	public LayoutEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: the ImGui theme (ImGui), the menu widgets (UMG, SlateCore), the Mass config list in
		// the crowd settings panel (MassEntity, MassSpawner: UMassEntityConfigAsset, MassNavigation: avoidance parameters),
		// the floorplan settings and picture USiteImportSubsystem keeps (SiteImport: FFloorplanSettings, FGrayImage), the
		// congestion markers' density probes and level (CrowdHeatmap: FDensityProbe, ECongestionLevel in
		// CongestionMarkerSubsystem.h) and the replay tracks (CrowdReplay: IReplayTrack, FReplayTimelineMarker in
		// HeatmapReplayTrack.h, LayoutReplayTrack.h, CongestionMarkerSubsystem.h), the analysis report and its builder
		// (CrowdReport: FCrowdReport, FCrowdReportBuilder in CrowdReportSubsystem.h), the placed objects' materials
		// (DeveloperSettings: ULayoutObjectSettings)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "DeveloperSettings", "ImGui", "UMG", "SlateCore", "MassEntity", "MassSpawner", "MassNavigation", "SiteImport",
			"CrowdHeatmap", "CrowdReplay", "CrowdReport"
		});

		// Our other feature plugins: the layout places waypoints, spawners (CrowdSim) and throughput gates (CrowdAnalytics),
		// shows audio debug (CrowdAudio), hosts the station map hooks (StationMap). CrowdHeatmap (the runtime heatmap, the
		// congestion probes) and CrowdReplay (the replay timeline) are public above.
		PrivateDependencyModuleNames.AddRange(new string[] { "CrowdSim", "CrowdAnalytics", "CrowdAudio", "StationMap" });

		// The floorplan picture on the floor (ProceduralMeshComponent: AFloorplanUnderlay's quad)
		PrivateDependencyModuleNames.Add("ProceduralMeshComponent");

		// The analysis report's HTML export encodes its pictures as PNG (UCrowdReportSubsystem)
		PrivateDependencyModuleNames.Add("ImageWrapper");

		// Layout and project files (Json, JsonUtilities), the Mass config scan (AssetRegistry), the runtime navmesh
		// (NavigationSystem). Runtime model import (UModelImportSubsystem): glTFRuntime loads the models, Slate for the
		// drag-and-drop target on the game viewport and the file dialogs' parent window, HTTP only for URL-decoding file
		// names the way glTFRuntime does. The Windows Open dialog (GetOpenFileNameW) needs comdlg32.lib, which UBT links
		// for every Windows target.
		PrivateDependencyModuleNames.AddRange(new string[] {
			"Json", "JsonUtilities", "AssetRegistry", "NavigationSystem", "Slate", "InputCore", "glTFRuntime", "HTTP"
		});

		// The team's named layouts (FLayoutSaveLoad::GetTeamLayoutDirectory) are plain files read at runtime: staged with
		// the .exe as loose files. Project data, so $(ProjectDir), not the plugin's folder. The wildcards are expanded when UBT
		// runs, so a new layout ships after the next build. Only what a layout is made of: <name>.json, its models
		// (<name>_Models/) and its floorplan picture (<name>_Reference/), so nothing else left in the folder (e.g. an old
		// analysis report's *.ccreport, now per user in Saved/Reports) is packaged. UBT's FileFilter: "*.json" matches at
		// any depth, "*_Models/..." every file under a matching folder.
		RuntimeDependencies.Add("$(ProjectDir)/StationLayouts/*.json", StagedFileType.NonUFS);
		RuntimeDependencies.Add("$(ProjectDir)/StationLayouts/*_Models/...", StagedFileType.NonUFS);
		RuntimeDependencies.Add("$(ProjectDir)/StationLayouts/*_Reference/...", StagedFileType.NonUFS);

		// Ready-made models to bring in with Import model (UModelImportSubsystem), shipped as plain files next to the .exe
		// (<exe folder>/Gam300/ImportableModels): UXGD/ (the team's MRT train and escalator), Samples/ (Duck, Suzanne).
		// Outside Content/ so the editor doesn't offer to import them as assets. Everything under it, licences included
		RuntimeDependencies.Add("$(ProjectDir)/ImportableModels/...", StagedFileType.NonUFS);
		// The team's floorplans and drawings (USiteImportSubsystem::GetFloorplanDirectory), where File -> Import floorplan's
		// Open dialog starts: loose files too, so the .exe can import them
		RuntimeDependencies.Add("$(ProjectDir)/Floorplans/...", StagedFileType.NonUFS);
	}
}
