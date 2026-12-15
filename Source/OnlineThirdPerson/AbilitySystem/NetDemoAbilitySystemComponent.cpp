#include "AbilitySystem/NetDemoAbilitySystemComponent.h"

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "Character/NetDemoCharacterMovementComponent.h"
#include "NetDemoMode.h"
#include "OnlineThirdPerson.h"

namespace
{
	/**
	 * How many served requests the server remembers. Copies of one request stop coming within about a second (a round
	 * trip plus the resend of a lost RPC), and no player starts eight abilities in that time.
	 */
	constexpr int32 MaxRememberedKeys = 8;

	/** The prediction key of the activation in progress; input events of an active ability are filed under it. */
	FPredictionKey GetActivationPredictionKey(const FGameplayAbilitySpec& Spec)
	{
		const UGameplayAbility* Instance = Spec.GetPrimaryInstance();
		return Instance ? Instance->GetCurrentActivationInfo().GetActivationPredictionKey() : FPredictionKey();
	}
}

UNetDemoAbilitySystemComponent::FOnAbilityActivatedByInput UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput;

UNetDemoAbilitySystemComponent::UNetDemoAbilitySystemComponent()
{
	SetIsReplicatedByDefault(true);

	// Mixed: full gameplay effects replicate to the owning client only, everyone else gets just the tags.
	// Other clients never need effect durations or modifiers, so traffic does not grow with the number of players.
	ReplicationMode = EGameplayEffectReplicationMode::Mixed;
}

void UNetDemoAbilitySystemComponent::AbilityInputTagPressed(const FGameplayTag& InputTag)
{
	ABILITYLIST_SCOPE_LOCK();
	for (FGameplayAbilitySpec& Spec : ActivatableAbilities.Items)
	{
		if (!Spec.Ability || !Spec.GetDynamicSpecSourceTags().HasTagExact(InputTag))
		{
			continue;
		}

		Spec.InputPressed = true;
		if (Spec.IsActive())
		{
			// An already running ability may be waiting for this press (WaitInputPress); the task forwards it to the server.
			AbilitySpecInputPressed(Spec);
			InvokeReplicatedEvent(EAbilityGenericReplicatedEvent::InputPressed, Spec.Handle, GetActivationPredictionKey(Spec));
		}
		else
		{
			ActivateFromInput(Spec, InputTag);
		}
	}
}

void UNetDemoAbilitySystemComponent::AbilityInputTagReleased(const FGameplayTag& InputTag)
{
	ABILITYLIST_SCOPE_LOCK();
	for (FGameplayAbilitySpec& Spec : ActivatableAbilities.Items)
	{
		if (!Spec.Ability || !Spec.GetDynamicSpecSourceTags().HasTagExact(InputTag))
		{
			continue;
		}

		Spec.InputPressed = false;
		if (Spec.IsActive())
		{
			// A held ability hears about the release in InputReleased, a WaitInputRelease task through this event.
			AbilitySpecInputReleased(Spec);
			InvokeReplicatedEvent(EAbilityGenericReplicatedEvent::InputReleased, Spec.Handle, GetActivationPredictionKey(Spec));
		}
	}
}

void UNetDemoAbilitySystemComponent::ActivateFromInput(const FGameplayAbilitySpec& Spec, const FGameplayTag& InputTag)
{
	const UGameplayAbility* Instance = Spec.GetPrimaryInstance();
	const UNetDemoGameplayAbility* Ability = Cast<UNetDemoGameplayAbility>(Instance ? Instance : Spec.Ability.Get());

	// Only an ability that starts on this client can take data along. One that starts on the server is merely
	// requested from here, and the engine has no request with data for that case.
	const bool bStartsOnThisClient = Ability
		&& (Ability->GetNetExecutionPolicy() == EGameplayAbilityNetExecutionPolicy::LocalPredicted
			|| Ability->GetNetExecutionPolicy() == EGameplayAbilityNetExecutionPolicy::LocalOnly);

	// The payload is built only when activation can succeed: building it may cost a trace.
	FGameplayEventData Payload;
	bool bActivated = false;
	if (bStartsOnThisClient && Ability->CanActivateAbility(Spec.Handle, AbilityActorInfo.Get()) && Ability->MakeActivationPayload(*AbilityActorInfo, Payload))
	{
		// Activating "from an event" is the stock way to send data along: the engine then uses
		// ServerTryActivateAbilityWithEventData, and the payload reaches ActivateAbility on both sides.
		bActivated = TriggerAbilityFromGameplayEvent(Spec.Handle, AbilityActorInfo.Get(), InputTag, &Payload, *this);

		UNetDemoCharacterMovementComponent* Movement = Cast<UNetDemoCharacterMovementComponent>(AbilityActorInfo->MovementComponent.Get());
		if (bActivated && Movement && NetDemoMode::SendsActivationInMoves() && Ability->ShouldSendActivationInMoves())
		{
			// The RPC above has been sent as always: GAS has no way to leave it out. This copy is the fast one: it rides
			// in the move that starts the ability and in the moves after it, so a lost packet delays it by one frame only.
			FNetDemoMoveAbilityRequest Request;
			Request.AbilityHandle = Spec.Handle;
			Request.PredictionKey = GetActivationPredictionKey(Spec);
			Request.EventMagnitude = Payload.EventMagnitude;
			Movement->SendAbilityRequestInMoves(Request);
		}
	}
	else
	{
		bActivated = TryActivateAbility(Spec.Handle);
	}

	if (bActivated)
	{
		OnAbilityActivatedByInput.Broadcast(*this, InputTag);
	}
}

void UNetDemoAbilitySystemComponent::ServeActivationRequestFromMove(const FNetDemoMoveAbilityRequest& Request)
{
	// Logged only when a copy in a move is the first to arrive, which is when the RPC was lost or is held back.
	if (!RecentlyServedKeys.Contains(Request.PredictionKey.Current))
	{
		UE_LOG(LogNetDemo, Log, TEXT("Activation: a request from a move is served before its RPC, key=%d"), Request.PredictionKey.Current);
	}

	// The entry point the activation RPC ends in, so a request from a move passes the same checks and gets the same answer.
	FGameplayEventData Payload;
	Payload.EventMagnitude = Request.EventMagnitude;
	InternalServerTryActivateAbility(Request.AbilityHandle, true, Request.PredictionKey, &Payload);
}

void UNetDemoAbilitySystemComponent::InternalServerTryActivateAbility(FGameplayAbilitySpecHandle AbilityToActivate, bool InputPressed,
	const FPredictionKey& PredictionKey, const FGameplayEventData* TriggerEventData)
{
	// In the "after" mode one request reaches the server many times: as the RPC and inside several moves. The client
	// gives every activation a new prediction key, so a copy is recognised by its key and dropped, whatever the answer
	// to the first one was.
	if (PredictionKey.IsValidKey())
	{
		if (RecentlyServedKeys.Contains(PredictionKey.Current))
		{
			return;
		}
		if (RecentlyServedKeys.Num() == MaxRememberedKeys)
		{
			RecentlyServedKeys.RemoveAt(0);
		}
		RecentlyServedKeys.Add(PredictionKey.Current);
	}

	Super::InternalServerTryActivateAbility(AbilityToActivate, InputPressed, PredictionKey, TriggerEventData);
}
