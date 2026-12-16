#include "AbilitySystem/NetDemoAbilitySystemComponent.h"

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "Movement/NetDemoCharacterMovementComponent.h"
#include "NetDemoGameplayTags.h"
#include "NetDemoMode.h"

namespace
{
	/** The prediction key of the activation in progress. */
	FPredictionKey GetActivationPredictionKey(const FGameplayAbilitySpec& Spec)
	{
		const UGameplayAbility* Instance = Spec.GetPrimaryInstance();
		return Instance ? Instance->GetCurrentActivationInfo().GetActivationPredictionKey() : FPredictionKey();
	}
}

UNetDemoAbilitySystemComponent::FOnAbilityActivatedByInput UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput;

UNetDemoAbilitySystemComponent::UNetDemoAbilitySystemComponent()
{
	// Mixed: full gameplay effects replicate to the owning client only, everyone else gets just the tags.
	// Other clients never need effect durations or modifiers, so traffic does not grow with the number of players.
	ReplicationMode = EGameplayEffectReplicationMode::Mixed;
}

void UNetDemoAbilitySystemComponent::InitAbilityActorInfo(AActor* InOwnerActor, AActor* InAvatarActor)
{
	Super::InitAbilityActorInfo(InOwnerActor, InAvatarActor);

	// On a client this never fires: only the server receives moves.
	if (UNetDemoCharacterMovementComponent* Movement = GetMovement())
	{
		Movement->OnAbilityRequestReceived.BindUObject(this, &UNetDemoAbilitySystemComponent::HandleActivationRequestFromMove);
	}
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
		if (!Spec.IsActive())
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
			// A held ability ends here: the sprint.
			AbilitySpecInputReleased(Spec);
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
	const bool bHasPayload = bStartsOnThisClient
		&& Ability->CanActivateAbility(Spec.Handle, AbilityActorInfo.Get())
		&& Ability->MakeActivationPayload(*AbilityActorInfo, Payload);

	const bool bActivated = bHasPayload
		? ActivateWithPayload(Spec, *Ability, InputTag, Payload)
		: TryActivateAbility(Spec.Handle);
	if (bActivated)
	{
		OnAbilityActivatedByInput.Broadcast(*this, InputTag);
	}
}

bool UNetDemoAbilitySystemComponent::ActivateWithPayload(const FGameplayAbilitySpec& Spec, const UNetDemoGameplayAbility& Ability,
	const FGameplayTag& InputTag, const FGameplayEventData& Payload)
{
	// The host of a listen server has nobody to send moves to.
	UNetDemoCharacterMovementComponent* Movement = GetMovement();
	const bool bSendInMoves = Movement
		&& !IsOwnerActorAuthoritative()
		&& NetDemoMode::IsAfter()
		&& Ability.ShouldSendActivationInMoves();

	// Activating "from an event" is the stock way to send data along: the engine then uses
	// ServerTryActivateAbilityWithEventData, and the payload reaches ActivateAbility on both sides.
	// That RPC is sent in any case, so it carries a note when the server has to wait for the move. Holding it back on the
	// client would look like a leak to GAS, which expects every prediction key to leave by RPC (FScopedPredictionWindow).
	FGameplayEventData PayloadToSend = Payload;
	if (bSendInMoves)
	{
		PayloadToSend.InstigatorTags.AddTag(NetDemoTags::Request_InMoves);
	}
	const bool bActivated = TriggerAbilityFromGameplayEvent(Spec.Handle, AbilityActorInfo.Get(), InputTag, &PayloadToSend, *this);
	if (bActivated && bSendInMoves)
	{
		// Moves carry one request at a time, and nobody answers one that is replaced. It counts as refused here; otherwise its
		// predicted cost would stay on this client for good. If the server did serve it, replication brings the cost back.
		const FNetDemoMoveAbilityRequest& Unanswered = Movement->GetUnansweredAbilityRequest();
		if (Unanswered.IsValid())
		{
			ClientActivateAbilityFailed(Unanswered.AbilityHandle, Unanswered.PredictionKey.Current);
		}

		FNetDemoMoveAbilityRequest Request;
		Request.AbilityHandle = Spec.Handle;
		Request.PredictionKey = GetActivationPredictionKey(Spec);
		Request.EventMagnitude = Payload.EventMagnitude;
		Movement->SendAbilityRequestInMoves(Request);
	}
	return bActivated;
}

void UNetDemoAbilitySystemComponent::HandleActivationRequestFromMove(const FNetDemoMoveAbilityRequest& Request)
{
	// The client gives every activation a new prediction key, so a copy is recognised by its key and dropped, whatever the
	// answer to the first one was.
	if (Request.PredictionKey.Current == LastKeyHandledFromMove)
	{
		return;
	}
	LastKeyHandledFromMove = Request.PredictionKey.Current;

	// The entry point the activation RPC ends in, so a request from a move passes the same checks and gets the same answer.
	FGameplayEventData Payload;
	Payload.EventMagnitude = Request.EventMagnitude;
	InternalServerTryActivateAbility(Request.AbilityHandle, true, Request.PredictionKey, &Payload);
}

void UNetDemoAbilitySystemComponent::InternalServerTryActivateAbility(FGameplayAbilitySpecHandle AbilityToActivate,
	bool InputPressed, const FPredictionKey& PredictionKey, const FGameplayEventData* TriggerEventData)
{
	// The RPC arrives ahead of the moves in its packet and cannot say when the ability started. Serving it would start a dash
	// at the last move the server has: too early if moves were lost since. The move with the same request is right behind.
	if (TriggerEventData && TriggerEventData->InstigatorTags.HasTagExact(NetDemoTags::Request_InMoves))
	{
		return;
	}

	Super::InternalServerTryActivateAbility(AbilityToActivate, InputPressed, PredictionKey, TriggerEventData);
}

UNetDemoCharacterMovementComponent* UNetDemoAbilitySystemComponent::GetMovement() const
{
	return Cast<UNetDemoCharacterMovementComponent>(AbilityActorInfo->MovementComponent.Get());
}
