#include "AbilitySystem/Abilities/NetDemoAbility_Death.h"

#include "Abilities/Tasks/AbilityTask_WaitDelay.h"
#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameplayEffect.h"

UNetDemoAbility_Death::UNetDemoAbility_Death()
{
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;

	// The execution policy only says where the ability runs. Without this the server would still honour a client's
	// request to activate or end it, and a modified client could kill and respawn its own character at will.
	NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ServerOnly;
}

void UNetDemoAbility_Death::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	if (DeathEffect)
	{
		ApplyGameplayEffectToOwner(Handle, ActorInfo, ActivationInfo, DeathEffect.GetDefaultObject(), 1.f);
	}

	// Whatever the character was doing stops here. For abilities the owning client predicted, the server also tells
	// that client to cancel them.
	ActorInfo->AbilitySystemComponent->CancelAllAbilities(this);

	UAbilityTask_WaitDelay* DelayTask = UAbilityTask_WaitDelay::WaitDelay(this, RespawnDelay);
	DelayTask->OnFinish.AddDynamic(this, &UNetDemoAbility_Death::OnRespawnDelayFinished);
	DelayTask->ReadyForActivation();
}

void UNetDemoAbility_Death::OnRespawnDelayFinished()
{
	APawn* Pawn = Cast<APawn>(GetAvatarActorFromActorInfo());
	AController* Controller = Pawn ? Pawn->GetController() : nullptr;
	AGameModeBase* GameMode = GetWorld()->GetAuthGameMode();

	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, false);

	// The new character starts from the ability set again, so nothing has to be restored on the old one.
	// Destroying the pawn also releases its controller, which the game mode then gives a fresh pawn.
	if (Pawn)
	{
		Pawn->Destroy();
	}
	if (Controller && GameMode)
	{
		// The game mode would reuse the player's first start spot, where somebody may be standing by now.
		// Without one it picks a free spot.
		Controller->StartSpot = nullptr;
		GameMode->RestartPlayer(Controller);
	}
}
