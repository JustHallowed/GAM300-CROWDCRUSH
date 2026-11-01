using UnrealBuildTool;

public class CrowdAnalytics : ModuleRules
{
	public CrowdAnalytics(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: the proxy processor (MassEntity), the entity handles in the trigger and proxies
		// (MassCore)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "MassEntity", "MassCore"
		});

		// Agent transforms for the proxies (MassCommon, from MassGameplay); the gate's navmesh floor lookup
		// (NavigationSystem)
		PrivateDependencyModuleNames.AddRange(new string[] { "MassCommon", "NavigationSystem" });
	}
}
