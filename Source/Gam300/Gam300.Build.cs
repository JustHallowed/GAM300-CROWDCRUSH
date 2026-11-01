// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Gam300 : ModuleRules
{
	public Gam300(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicDependencyModuleNames.AddRange(new string[] { 
			"Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput",
			"MassCore", "MassEntity", "MassCommon", "MassMovement", "MassNavigation", "MassAIBehavior", "MassRepresentation", "MassActors",
			"MassNavMeshNavigation", "NavCorridor", "NavigationSystem", "AIModule", "DeveloperSettings", "StateTreeModule", "MassSignals",
			"AssetRegistry"
		});

		// Our feature plugins (Plugins/, see Docs/PluginMigration.md) that the code still in Gam300 and the tests use
		PrivateDependencyModuleNames.AddRange(new string[] { "CrowdAudio", "CrowdAnalytics" });

		PrivateDependencyModuleNames.AddRange(new string[] { "ImGui", "Json", "JsonUtilities", "AssetRegistry" });

		// OSM station map: SQLiteCore and ProceduralMeshComponent for AOsmMapActor, EngineSettings for UGameMapsSettings
		// (the map's Back to menu button)
		PrivateDependencyModuleNames.AddRange(new string[] { "SQLiteCore", "ProceduralMeshComponent", "EngineSettings" });

		// UMG for the main menu. Runtime model import (UModelImportSubsystem): glTFRuntime loads the models, Slate for the
		// drag-and-drop target on the game viewport, HTTP only for URL-decoding file names the way glTFRuntime does.
		// The Windows Open dialog (GetOpenFileNameW) needs comdlg32.lib, which UBT links for every Windows target.
		PrivateDependencyModuleNames.AddRange(new string[] { "UMG", "Slate", "SlateCore", "glTFRuntime", "HTTP" });

		// The team's named layouts (FLayoutSaveLoad::GetTeamLayoutDirectory) are plain files read at runtime: staged with
		// the .exe as loose files. The wildcard is expanded when UBT runs, so a new layout ships after the next build.
		RuntimeDependencies.Add("$(ProjectDir)/StationLayouts/...", StagedFileType.NonUFS);

		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
