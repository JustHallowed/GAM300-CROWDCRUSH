using UnrealBuildTool;

public class CrowdReport : ModuleRules
{
	public CrowdReport(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: the settings (DeveloperSettings), the density probe and the congestion level
		// (CrowdHeatmap), the recording and timeline markers (CrowdReplay)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "DeveloperSettings", "CrowdHeatmap", "CrowdReplay"
		});

		// PNG encoding of the report's pictures (CrowdReportPictures)
		PrivateDependencyModuleNames.AddRange(new string[] { "ImageWrapper" });
	}
}
