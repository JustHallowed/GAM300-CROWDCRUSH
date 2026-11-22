// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// The game module: the features live in plugins (Plugins/, see Docs/PluginMigration.md). Gam300 holds the CrowdCrush.*
// automation tests, which cover every plugin.
public class Gam300 : ModuleRules
{
	public Gam300(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "MassEntity", "MassCommon", "MassActors", "MassRepresentation" });

		// Our feature plugins
		PrivateDependencyModuleNames.AddRange(new string[] { "CrowdSim", "CrowdAnalytics", "CrowdHeatmap", "CrowdAudio", "StationMap", "LayoutEditor", "SiteImport", "CrowdReplay", "LayoutAgent", "CrowdReport" });

		// What the tests use directly: Mass queries over the agents (MassEntity, MassCore, MassCommon, MassNavigation), layout
		// JSON (Json, JsonUtilities), the station map's meshes (ProceduralMeshComponent), an ImGui context for the theme's
		// fonts (ImGui), lane routes and the path follower's short path (MassNavMeshNavigation, NavCorridor, ZoneGraph), the
		// runtime navmesh built round placed objects (NavigationSystem), encoding a test floorplan PNG (ImageWrapper, ImageCore)
		PrivateDependencyModuleNames.AddRange(new string[] {
			"MassEntity", "MassCore", "MassCommon", "MassNavigation", "MassNavMeshNavigation", "NavCorridor", "ZoneGraph", "Json", "JsonUtilities",
			"ProceduralMeshComponent", "ImGui", "NavigationSystem", "ImageWrapper", "ImageCore"
		});
	}
}
