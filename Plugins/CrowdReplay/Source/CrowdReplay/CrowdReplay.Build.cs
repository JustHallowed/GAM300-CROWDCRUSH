using UnrealBuildTool;

public class CrowdReplay : ModuleRules
{
	public CrowdReplay(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: the settings (DeveloperSettings), entity handles (MassEntity, MassCore), the agents'
		// rolled personality (CrowdSim)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "DeveloperSettings", "MassEntity", "MassCore", "CrowdSim"
		});

		// Only the .cpp files: spawning restored agents and their entity config (MassSpawner), their fragments (MassCommon,
		// MassMovement, MassNavigation), the agent mesh and the live crowd's visualizer (MassRepresentation). No heatmap or
		// gate code: those are replayed by tracks registered from outside (IReplayTrack)
		PrivateDependencyModuleNames.AddRange(new string[] {
			"MassCommon", "MassSpawner", "MassMovement", "MassNavigation", "MassRepresentation"
		});
	}
}
