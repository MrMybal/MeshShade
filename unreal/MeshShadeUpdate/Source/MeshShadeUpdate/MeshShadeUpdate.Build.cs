// SPDX-License-Identifier: GPL-3.0-or-later
using UnrealBuildTool;

public class MeshShadeUpdate : ModuleRules
{
    public MeshShadeUpdate(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "AnimationCore", "Json", "MeshDescription", "SkeletalMeshDescription", "StaticMeshDescription" });
    }
}
