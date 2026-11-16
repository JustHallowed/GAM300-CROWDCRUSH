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
		PrivateDependencyModuleNames.AddRange(new string[] { "CrowdSim", "CrowdAnalytics", "CrowdAudio", "StationMap", "LayoutEditor", "SiteImport", "CrowdReplay", "LayoutAgent" });

		// What the tests use directly: Mass queries over the agents (MassEntity, MassCore, MassCommon, MassNavigation), layout
		// JSON (Json, JsonUtilities), the station map's meshes (ProceduralMeshComponent), an ImGui context for the theme's
		// fonts (ImGui), encoding a test floorplan PNG (ImageWrapper, ImageCore)
		PrivateDependencyModuleNames.AddRange(new string[] {
			"MassEntity", "MassCore", "MassCommon", "MassNavigation", "Json", "JsonUtilities", "ProceduralMeshComponent", "ImGui",
			"ImageWrapper", "ImageCore"
		});
	}
}
