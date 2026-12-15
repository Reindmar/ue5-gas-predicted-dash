#pragma once

#include "Abilities/GameplayAbility.h"
#include "NetDemoGameplayAbility.generated.h"

/**
 * Base class of the project's abilities. It adds one thing to UGameplayAbility: an ability may attach data gathered on the
 * owning client (aim direction, hit targets) to its activation request, so the request and its data travel in one reliable RPC
 * and can never arrive apart.
 * Instances exist on the owning client and on the server, never on other clients.
 */
UCLASS(Abstract)
class UNetDemoGameplayAbility : public UGameplayAbility
{
	GENERATED_BODY()

public:
	UNetDemoGameplayAbility();

	/**
	 * Called by UNetDemoAbilitySystemComponent on the owning client right before activation.
	 * Return true after filling OutPayload: both the local and the server ActivateAbility then receive it as TriggerEventData.
	 * The payload comes from the client, so the server must treat it as a claim to verify, not as a fact.
	 * Not called for abilities that start on the server (ServerInitiated, ServerOnly): those activate without a payload.
	 */
	virtual bool MakeActivationPayload(const FGameplayAbilityActorInfo& ActorInfo, FGameplayEventData& OutPayload) const;

	/**
	 * True for an ability that should start in the same character move on the client and on the server, which is an
	 * ability that moves the character. In the "after" mode UNetDemoAbilitySystemComponent then sends its activation
	 * request inside that move as well. Of the payload only EventMagnitude fits into a move.
	 */
	virtual bool ShouldSendActivationInMoves() const { return false; }
};
