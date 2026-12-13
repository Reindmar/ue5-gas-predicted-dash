#include "AbilitySystem/NetDemoGameplayAbility.h"

UNetDemoGameplayAbility::UNetDemoGameplayAbility()
{
	// One instance per character lives for as long as the ability is granted, so an ability can keep state between
	// activations and nothing is allocated per activation.
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
}

bool UNetDemoGameplayAbility::MakeActivationPayload(const FGameplayAbilityActorInfo& ActorInfo, FGameplayEventData& OutPayload) const
{
	return false;
}
