using UnrealBuildTool;

public class LayoutAgent : ModuleRules
{
	public LayoutAgent(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: the settings (DeveloperSettings), tool arguments and results (Json)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "DeveloperSettings", "Json"
		});

		// Only the .cpp files: the MCP endpoint (HTTPServer), path checks (NavigationSystem), the top-down capture as PNG
		// (ImageWrapper), personality values as JSON (JsonUtilities). Our plugins: the layout editor it drives, the spawners
		// and waypoints (CrowdSim), gates (CrowdAnalytics), heatmaps (CrowdHeatmap), going back to the end of the replay
		// timeline (CrowdReplay), a floorplan's settings (SiteImport), journey times from the recording (CrowdReport)
		PrivateDependencyModuleNames.AddRange(new string[] {
			"HTTP", "HTTPServer", "NavigationSystem", "ImageWrapper", "JsonUtilities",
			"LayoutEditor", "CrowdSim", "CrowdAnalytics", "CrowdHeatmap", "CrowdReplay", "SiteImport", "CrowdReport"
		});
	}
}
