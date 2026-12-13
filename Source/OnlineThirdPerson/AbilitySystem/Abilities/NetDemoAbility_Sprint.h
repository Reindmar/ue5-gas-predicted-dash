#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_Sprint.generated.h"

/**
 * Sprint: while the input is held, asks the movement component to run.
 * Runs only on the owning client and sends nothing itself. The request travels as a flag inside every movement update
 * (UNetDemoCharacterMovementComponent), and the server decides from attributes and tags whether the character may run.
 * Being an ability lets tags block it and effects cancel it like any other action.
 */
UCLASS(Abstract)
class UNetDemoAbility_Sprint : public UNetDemoGameplayAbility
{
	GENERATED_BODY()

public:
	UNetDemoAbility_Sprint();

	virtual void InputReleased(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo) override;

protected:
	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;

private:
	static void SetSprintInput(const FGameplayAbilityActorInfo* ActorInfo, bool bWantsToSprint);
};
