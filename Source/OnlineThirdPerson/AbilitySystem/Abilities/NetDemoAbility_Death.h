#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_Death.generated.h"

class UGameplayEffect;

/**
 * Death: marks the owner dead with a gameplay effect and, after a delay, gives the player a new character.
 * Runs only on the server, started by the gameplay event the attribute set sends when health reaches zero.
 * Every other machine learns about the death from the State.Dead tag that the effect grants.
 */
UCLASS(Abstract)
class UNetDemoAbility_Death : public UNetDemoGameplayAbility
{
	GENERATED_BODY()

public:
	UNetDemoAbility_Death();

protected:
	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;

private:
	UFUNCTION()
	void OnRespawnDelayFinished();

	/** Grants State.Dead and cancels whatever the character was doing. Stays until the character is destroyed. */
	UPROPERTY(EditDefaultsOnly, Category = "Death")
	TSubclassOf<UGameplayEffect> DeathEffect;

	UPROPERTY(EditDefaultsOnly, Category = "Death", meta = (ClampMin = "0.1", Units = "s"))
	float RespawnDelay = 3.f;
};
