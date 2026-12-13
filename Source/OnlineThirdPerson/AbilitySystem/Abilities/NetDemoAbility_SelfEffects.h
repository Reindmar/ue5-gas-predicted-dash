#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_SelfEffects.generated.h"

class UGameplayEffect;

/**
 * Applies the configured gameplay effects to the ability's owner and ends.
 * Covers self buffs started by input (the owning client predicts the effects, the server confirms them) and reactions the
 * server starts from a gameplay event, such as exhaustion when stamina runs out.
 */
UCLASS(Abstract)
class UNetDemoAbility_SelfEffects : public UNetDemoGameplayAbility
{
	GENERATED_BODY()

protected:
	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;

private:
	UPROPERTY(EditDefaultsOnly, Category = "Effects")
	TArray<TSubclassOf<UGameplayEffect>> EffectsToApply;
};
