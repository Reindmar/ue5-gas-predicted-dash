#include "AbilitySystem/Abilities/NetDemoAbility_Sprint.h"

#include "Character/NetDemoCharacterMovementComponent.h"

UNetDemoAbility_Sprint::UNetDemoAbility_Sprint()
{
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalOnly;
}

void UNetDemoAbility_Sprint::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	// No commit: a cost or cooldown effect could not be applied by an ability that the server never runs.
	SetSprintInput(ActorInfo, true);
}

void UNetDemoAbility_Sprint::InputReleased(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo)
{
	EndAbility(Handle, ActorInfo, ActivationInfo, false, false);
}

void UNetDemoAbility_Sprint::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	// Every way the ability can end on this client passes here, so the request is always withdrawn.
	SetSprintInput(ActorInfo, false);

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UNetDemoAbility_Sprint::SetSprintInput(const FGameplayAbilityActorInfo* ActorInfo, bool bWantsToSprint)
{
	if (UNetDemoCharacterMovementComponent* Movement = Cast<UNetDemoCharacterMovementComponent>(ActorInfo->MovementComponent.Get()))
	{
		Movement->SetSprintInput(bWantsToSprint);
	}
}
