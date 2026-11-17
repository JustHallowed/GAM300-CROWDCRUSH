using UnrealBuildTool;

public class CrowdHeatmap : ModuleRules
{
	public CrowdHeatmap(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: the heatmap's agent query (MassEntity; MassCore for the entity types it pulls in), the
		// settings (DeveloperSettings)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "MassEntity", "MassCore", "DeveloperSettings"
		});

		// Agent transforms the heatmap counts (MassCommon, from MassGameplay)
		PrivateDependencyModuleNames.AddRange(new string[] { "MassCommon" });
	}
}
