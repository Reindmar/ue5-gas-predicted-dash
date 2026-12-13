#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_Sprint.generated.h"

/**
 * Sprint: while the input is held, asks the movement component to run.
 * Runs only on the owning client and sends nothing itself. The request travels as a flag inside every movement update
 * (UNetDemoCharacterMovementComponent), and each machine's movement component decides from tags whether the request is
 * granted. The server never sees this ability, so nothing on the server can block or cancel it: it is only the held key
 * in the shape of an ability, started through the same input path as the others.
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
