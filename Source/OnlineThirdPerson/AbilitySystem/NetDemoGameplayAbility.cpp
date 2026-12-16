#include "AbilitySystem/NetDemoGameplayAbility.h"

#include "GameplayEffect.h"
#include "NetDemoGameplayTags.h"

UNetDemoGameplayAbility::UNetDemoGameplayAbility()
{
	// One instance per character lives for as long as the ability is granted, so an ability can keep state between
	// activations and nothing is allocated per activation.
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
}

bool UNetDemoGameplayAbility::MakeActivationPayload(const FGameplayAbilityActorInfo& ActorInfo,
	FGameplayEventData& OutPayload) const
{
	return false;
}

const FGameplayTagContainer* UNetDemoGameplayAbility::GetCooldownTags() const
{
	return &CooldownTags;
}

void UNetDemoGameplayAbility::ApplyCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo) const
{
	FNetDemoEffectToApply Cooldown;
	Cooldown.Effect = CooldownGameplayEffectClass;
	Cooldown.Magnitudes.Add(NetDemoTags::Data_Duration, CooldownDuration);

	const FGameplayEffectSpecHandle Spec = MakeEffectSpec(Cooldown, Handle, ActorInfo, ActivationInfo);
	if (Spec.IsValid())
	{
		// Tags given to one application of an effect replicate with it, and as plain tags to clients that do not own it.
		Spec.Data->DynamicGrantedTags.AppendTags(CooldownTags);
		ApplyGameplayEffectSpecToOwner(Handle, ActorInfo, ActivationInfo, Spec);
	}
}

FGameplayEffectSpecHandle UNetDemoGameplayAbility::MakeEffectSpec(const FNetDemoEffectToApply& EffectToApply,
	const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo) const
{
	if (!EffectToApply.Effect)
	{
		return FGameplayEffectSpecHandle();
	}

	const FGameplayEffectSpecHandle Spec = MakeOutgoingGameplayEffectSpec(Handle, ActorInfo, ActivationInfo, EffectToApply.Effect,
		GetAbilityLevel(Handle, ActorInfo));
	if (Spec.IsValid())
	{
		for (const TPair<FGameplayTag, float>& Magnitude : EffectToApply.Magnitudes)
		{
			Spec.Data->SetSetByCallerMagnitude(Magnitude.Key, Magnitude.Value);
		}
	}
	return Spec;
}
