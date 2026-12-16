using UnrealBuildTool;

/// <summary>
/// The measuring stand: stopwatch, corrections, the HUD that shows them and keys for filming. It depends on the game and listens
/// to its events; the game does not know it exists, so the game module builds and plays without this one.
/// </summary>
public class OnlineThirdPersonDiagnostics : ModuleRules
{
	public OnlineThirdPersonDiagnostics(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"EnhancedInput",
			"GameplayAbilities",
			"GameplayTags",
			"InputCore",
			"OnlineThirdPerson",
			"Slate",
			"SlateCore"
		});

		PublicIncludePaths.Add("OnlineThirdPersonDiagnostics");
	}
}
