using UnrealBuildTool;

public class StationMap : ModuleRules
{
	public StationMap(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: the station list settings (DeveloperSettings)
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "DeveloperSettings" });

		// Only the .cpp files: the map database (SQLiteCore), the map and marker meshes (ProceduralMeshComponent), the
		// map's ImGui overlay and Back to menu button (ImGui), the menu level for that button (EngineSettings:
		// UGameMapsSettings), the map camera's keys (InputCore: EKeys)
		PrivateDependencyModuleNames.AddRange(new string[] { "SQLiteCore", "ProceduralMeshComponent", "ImGui", "EngineSettings", "InputCore" });
	}
}
