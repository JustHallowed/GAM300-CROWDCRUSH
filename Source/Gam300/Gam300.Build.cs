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
			"MassNavMeshNavigation", "NavCorridor", "NavigationSystem", "AIModule", "DeveloperSettings", "StateTreeModule", "MassSignals"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { "ImGui", "Json", "JsonUtilities", "AssetRegistry" });

		// Uncomment if you are using Slate UI
		PrivateDependencyModuleNames.AddRange(new string[] { "UMG", "Slate", "SlateCore" });	//Using for main menu
		
		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
