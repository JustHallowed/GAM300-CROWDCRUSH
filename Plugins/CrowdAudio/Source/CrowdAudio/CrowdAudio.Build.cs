using UnrealBuildTool;

public class CrowdAudio : ModuleRules
{
	public CrowdAudio(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: the processor (MassEntity), the settings (DeveloperSettings), the voice slots'
		// entity handles (MassCore)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "DeveloperSettings", "MassEntity", "MassCore"
		});

		// Agent transforms and velocities (MassCommon, MassMovement from MassGameplay); the reverb probe's navmesh floor
		// lookup (NavigationSystem)
		PrivateDependencyModuleNames.AddRange(new string[] { "MassCommon", "MassMovement", "NavigationSystem" });
	}
}
