#include "AbilitySystem/NetDemoAbilitySystemComponent.h"

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "Character/NetDemoCharacterMovementComponent.h"
#include "NetDemoMode.h"

namespace
{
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
		bActivated = ActivateWithPayload(Spec, *Ability, InputTag, Payload);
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

bool UNetDemoAbilitySystemComponent::ActivateWithPayload(const FGameplayAbilitySpec& Spec, const UNetDemoGameplayAbility& Ability,
	const FGameplayTag& InputTag, FGameplayEventData& Payload)
{
	// The host of a listen server has nobody to send moves to.
	UNetDemoCharacterMovementComponent* Movement = Cast<UNetDemoCharacterMovementComponent>(AbilityActorInfo->MovementComponent.Get());
	const bool bSendInMoves = Movement && !IsOwnerActorAuthoritative() && NetDemoMode::SendsActivationInMoves() && Ability.ShouldSendActivationInMoves();
	const TGuardValue<bool> ActivationGuard(bActivationTravelsInMoves, bSendInMoves);

	// Activating "from an event" is the stock way to send data along: the engine then uses
	// ServerTryActivateAbilityWithEventData, and the payload reaches ActivateAbility on both sides.
	const bool bActivated = TriggerAbilityFromGameplayEvent(Spec.Handle, AbilityActorInfo.Get(), InputTag, &Payload, *this);
	if (bActivated && bSendInMoves)
	{
		// Moves carry one request at a time. One that is replaced before it was answered never reaches the server, so it counts
		// as refused; otherwise its predicted cost would stay on this client for good.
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

void UNetDemoAbilitySystemComponent::ServeActivationRequestFromMove(const FNetDemoMoveAbilityRequest& Request)
{
	// The client gives every activation a new prediction key, so a copy is recognised by its key and dropped, whatever the
	// answer to the first one was.
	if (Request.PredictionKey.Current == LastKeyServedFromMove)
	{
		return;
	}
	LastKeyServedFromMove = Request.PredictionKey.Current;

	// The entry point the activation RPC ends in, so a request from a move passes the same checks and gets the same answer.
	FGameplayEventData Payload;
	Payload.EventMagnitude = Request.EventMagnitude;
	InternalServerTryActivateAbility(Request.AbilityHandle, true, Request.PredictionKey, &Payload);
}

bool UNetDemoAbilitySystemComponent::CallRemoteFunction(UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack)
{
	// GAS sends this RPC straight from the activation and has no switch for it. It would reach the server ahead of the moves in
	// the same packet and, not knowing when the ability started, start a dash at the last move the server has: too early if
	// moves were lost since.
	if (bActivationTravelsInMoves
		&& Function->GetFName() == GET_FUNCTION_NAME_CHECKED(UNetDemoAbilitySystemComponent, ServerTryActivateAbilityWithEventData))
	{
		// Only this one: an ability that the activation starts in its turn asks the server for itself.
		bActivationTravelsInMoves = false;
		return true;
	}

	return Super::CallRemoteFunction(Function, Parameters, OutParms, Stack);
}
