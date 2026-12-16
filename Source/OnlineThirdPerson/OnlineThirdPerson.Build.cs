using UnrealBuildTool;

public class OnlineThirdPerson : ModuleRules
{
	public OnlineThirdPerson(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayAbilities",
			"GameplayTags",
			"GameplayTasks"
		});

		PrivateDependencyModuleNames.Add("EnhancedInput");

		PublicIncludePaths.Add("OnlineThirdPerson");
	}
}
