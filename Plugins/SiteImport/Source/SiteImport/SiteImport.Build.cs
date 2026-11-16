using UnrealBuildTool;

public class SiteImport : ModuleRules
{
	public SiteImport(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: FVector, TArray (Core), the reflected FFloorplanSettings (CoreUObject)
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject" });

		// Floorplan images: decoding PNG/JPG/BMP (ImageWrapper) into an FImage and converting its format (ImageCore)
		PrivateDependencyModuleNames.AddRange(new string[] { "ImageWrapper", "ImageCore" });
	}
}
