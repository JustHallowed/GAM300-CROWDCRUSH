using UnrealBuildTool;

public class CrowdSim : ModuleRules
{
	public CrowdSim(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: fragments and processors (MassEntity, MassCore, MassCommon), the agent trait and
		// spawner configs (MassSpawner), navigation fragments (MassNavigation, MassNavMeshNavigation), the StateTree tasks
		// (MassAIBehavior, StateTreeModule), path corridors and navmesh callbacks (NavCorridor, NavigationSystem)
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine",
			"MassEntity", "MassCore", "MassCommon", "MassSpawner", "MassNavigation", "MassNavMeshNavigation", "MassAIBehavior",
			"StateTreeModule", "NavCorridor", "NavigationSystem",
			// Project Settings pages (UCrowdLaneSettings)
			"DeveloperSettings",
			// Lanes for corridors and gantries, built at runtime (UCrowdZoneSubsystem)
			"ZoneGraph",
			// The shared personality file (UCrowdPersonalityLibrary): its values as JSON (FJsonObjectWrapper)
			"Json", "JsonUtilities",
		});

		// Only the .cpp files: movement, LOD and representation fragments, actor and signal subsystems, Detour (the navmesh query
		// filter that keeps routes out of zones closed to them), finding the personality profiles (AssetRegistry)
		PrivateDependencyModuleNames.AddRange(new string[] {
			"MassMovement", "MassRepresentation", "MassActors", "MassSignals", "MassLOD", "Navmesh", "AssetRegistry"
		});

		// The shared personality file next to the PP_* assets (UCrowdPersonalityLibrary::GetTeamFilePath) is a plain file read
		// at runtime: staged with the .exe as a loose file. Project data, so $(ProjectDir); the wildcard allows none yet
		RuntimeDependencies.Add("$(ProjectDir)/Content/Mass/Config/Personalities/*.json", StagedFileType.NonUFS);
	}
}
