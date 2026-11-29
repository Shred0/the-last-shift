// SPDX-License-Identifier: MIT

using UnrealBuildTool;

public class TheLastShift : ModuleRules
{
	public TheLastShift(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"UMG"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"DeveloperSettings",
			"LidarScan",
			"NavigationSystem",
			"PCG",
			"StdCore",
			"Slate",
			"SlateCore"
		});

		// Frame timing for the tls.* debug commands (Private/Debug), which are compiled out of Shipping; and the recording of the
		// game's own audio output (tls.Audio.Record, the loops' seams).
		if (Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"AudioMixer",
				"RenderCore",
				"RHI"
			});
		}
	}
}
