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
		// HeatmapReplayTrack.h, LayoutReplayTrack.h, CongestionMarkerSubsystem.h)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "ImGui", "UMG", "SlateCore", "MassEntity", "MassSpawner", "MassNavigation", "SiteImport",
			"CrowdHeatmap", "CrowdReplay"
		});

		// Our other feature plugins: the layout places waypoints, spawners (CrowdSim) and throughput gates (CrowdAnalytics),
		// shows audio debug (CrowdAudio), hosts the station map hooks (StationMap). CrowdHeatmap (the runtime heatmap, the
		// congestion probes) and CrowdReplay (the replay timeline) are public above.
		PrivateDependencyModuleNames.AddRange(new string[] { "CrowdSim", "CrowdAnalytics", "CrowdAudio", "StationMap" });

		// The floorplan picture on the floor (ProceduralMeshComponent: AFloorplanUnderlay's quad)
		PrivateDependencyModuleNames.Add("ProceduralMeshComponent");

		// Layout and project files (Json, JsonUtilities), the Mass config scan (AssetRegistry), the runtime navmesh
		// (NavigationSystem). Runtime model import (UModelImportSubsystem): glTFRuntime loads the models, Slate for the
		// drag-and-drop target on the game viewport and the file dialogs' parent window, HTTP only for URL-decoding file
		// names the way glTFRuntime does. The Windows Open dialog (GetOpenFileNameW) needs comdlg32.lib, which UBT links
		// for every Windows target.
		PrivateDependencyModuleNames.AddRange(new string[] {
			"Json", "JsonUtilities", "AssetRegistry", "NavigationSystem", "Slate", "glTFRuntime", "HTTP"
		});

		// The team's named layouts (FLayoutSaveLoad::GetTeamLayoutDirectory) are plain files read at runtime: staged with
		// the .exe as loose files. Project data, so $(ProjectDir), not the plugin's folder. The wildcard is expanded when UBT
		// runs, so a new layout ships after the next build.
		RuntimeDependencies.Add("$(ProjectDir)/StationLayouts/...", StagedFileType.NonUFS);
	}
}
