#include "AbilitySystem/NetDemoAbilitySet.h"

#include "AbilitySystemComponent.h"

void UNetDemoAbilitySet::GiveToAbilitySystem(UAbilitySystemComponent& AbilitySystem) const
{
	check(AbilitySystem.IsOwnerActorAuthoritative());

	for (const FNetDemoAbilitySet_Ability& Entry : GrantedAbilities)
	{
		if (!Entry.Ability)
		{
			continue;
		}

		FGameplayAbilitySpec Spec(Entry.Ability);
		if (Entry.InputTag.IsValid())
		{
			// Spec tags replicate to the owning client, which is where input is matched against them.
			Spec.GetDynamicSpecSourceTags().AddTag(Entry.InputTag);
		}
		AbilitySystem.GiveAbility(Spec);
	}

	for (const TSubclassOf<UGameplayEffect>& EffectClass : GrantedEffects)
	{
		if (!EffectClass)
		{
			continue;
		}

		const FGameplayEffectSpecHandle Spec = AbilitySystem.MakeOutgoingSpec(EffectClass, 1.f,
			AbilitySystem.MakeEffectContext());
		if (Spec.IsValid())
		{
			AbilitySystem.ApplyGameplayEffectSpecToSelf(*Spec.Data);
		}
	}
}
