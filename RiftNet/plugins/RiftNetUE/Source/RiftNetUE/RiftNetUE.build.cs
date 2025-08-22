using UnrealBuildTool;
using System.IO;

public class RiftNetUE : ModuleRules
{
    public RiftNetUE(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] {
            "Core","CoreUObject","Engine","Projects","UMG","EnhancedInput"
        });

        bEnableExceptions = true;

        // Includes for your public headers
        PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "ThirdParty", "RiftNet", "include"));

        if (Target.Platform == UnrealTargetPlatform.Win64)
        {
            string libDir = Path.Combine(ModuleDirectory, "ThirdParty", "RiftNet", "lib", "Win64");
            PublicAdditionalLibraries.Add(Path.Combine(libDir, "RiftNet.lib")); // if static
            // If it’s a DLL:
            // PublicDelayLoadDLLs.Add("RiftNet.dll");
            // RuntimeDependencies.Add(Path.Combine(libDir, "RiftNet.dll"));
        }
    }
}
