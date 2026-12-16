using UnrealBuildTool;

/// <summary>
/// The measuring stand: stopwatch, correction counter and the HUD that shows them. It depends on the game and listens to its
/// events; the game does not know it exists, so the game module builds and plays without this one.
/// </summary>
public class OnlineThirdPersonDiagnostics : ModuleRules
{
	public OnlineThirdPersonDiagnostics(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayTags"
		});

		PrivateDependencyModuleNames.AddRange(new string[] {
			"EnhancedInput",
			"GameplayAbilities",
			"InputCore",
			"OnlineThirdPerson"
		});

		PublicIncludePaths.Add("OnlineThirdPersonDiagnostics");
	}
}
