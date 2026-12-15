#include "AbilitySystem/Abilities/NetDemoAbility_SelfEffects.h"

#include "GameplayEffect.h"

void UNetDemoAbility_SelfEffects::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	for (const FNetDemoEffectToApply& EffectToApply : EffectsToApply)
	{
		const FGameplayEffectSpecHandle Spec = MakeEffectSpec(EffectToApply, Handle, ActorInfo, ActivationInfo);
		if (Spec.IsValid())
		{
			ApplyGameplayEffectSpecToOwner(Handle, ActorInfo, ActivationInfo, Spec);
		}
	}

	EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}
