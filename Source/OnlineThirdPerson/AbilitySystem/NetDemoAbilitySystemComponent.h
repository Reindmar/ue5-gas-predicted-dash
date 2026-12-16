#pragma once

#include "AbilitySystemComponent.h"
#include "NetDemoAbilitySystemComponent.generated.h"

class UNetDemoCharacterMovementComponent;
class UNetDemoGameplayAbility;
struct FNetDemoMoveAbilityRequest;

/**
 * Takes an input press all the way to ability activation on the owning client and on the server.
 * The two input functions are called by ANetDemoCharacter on the owning client only. From there on activation follows the
 * stock GAS path: the client predicts, a reliable RPC asks the server, the server confirms or rejects.
 * In the "after" mode (NetDemoMode) the request of an ability that asks for it travels inside character moves instead of the
 * RPC, because only a move can say when the ability started.
 */
UCLASS()
class UNetDemoAbilitySystemComponent : public UAbilitySystemComponent
{
	GENERATED_BODY()

public:
	UNetDemoAbilitySystemComponent();

	/**
	 * Fired on the owning client when an input press has started an ability.
	 * Static, so a listener does not have to track which character is the local one. In Play In Editor it fires
	 * for every client world of the process; listeners compare worlds.
	 */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAbilityActivatedByInput,
		const UNetDemoAbilitySystemComponent& /*AbilitySystem*/, const FGameplayTag& /*InputTag*/);
	static ONLINETHIRDPERSON_API FOnAbilityActivatedByInput OnAbilityActivatedByInput;

	void AbilityInputTagPressed(const FGameplayTag& InputTag);
	void AbilityInputTagReleased(const FGameplayTag& InputTag);

	virtual void InitAbilityActorInfo(AActor* InOwnerActor, AActor* InAvatarActor) override;

protected:
	/** Every RPC of this component leaves through here. Holds back the activation RPC of a request that travels in moves. */
	virtual bool CallRemoteFunction(UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack) override;

private:
	void ActivateFromInput(const FGameplayAbilitySpec& Spec, const FGameplayTag& InputTag);

	/** Starts an ability on the owning client with the data it gathered, and sends the request to the server. */
	bool ActivateWithPayload(const FGameplayAbilitySpec& Spec, const UNetDemoGameplayAbility& Ability,
		const FGameplayTag& InputTag, const FGameplayEventData& Payload);

	/**
	 * Server: an activation request that a client's move carried; called by the movement component right before
	 * it simulates that move, once for every move that repeats the request. The request is a client's word and goes
	 * through every check the activation RPC goes through.
	 */
	void ServeActivationRequestFromMove(const FNetDemoMoveAbilityRequest& Request);

	UNetDemoCharacterMovementComponent* GetMovement() const;

	/** Owning client: true while an ability is being activated whose request travels in moves. */
	bool bActivationTravelsInMoves = false;

	/** Server: the prediction key of the last request served from a move. Moves carry one request at a time and repeat it. */
	FPredictionKey::KeyType LastKeyServedFromMove = 0;
};
