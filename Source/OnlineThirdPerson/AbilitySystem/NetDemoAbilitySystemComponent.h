#pragma once

#include "AbilitySystemComponent.h"
#include "NetDemoAbilitySystemComponent.generated.h"

/**
 * Turns a pressed or released input tag into ability activation.
 * The two input functions are called by ANetDemoCharacter on the owning client only. From there on activation follows the
 * stock GAS path: the client predicts, a reliable RPC asks the server, the server confirms or rejects.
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
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAbilityActivatedByInput, const UNetDemoAbilitySystemComponent& /*AbilitySystem*/, const FGameplayTag& /*InputTag*/);
	static FOnAbilityActivatedByInput OnAbilityActivatedByInput;

	void AbilityInputTagPressed(const FGameplayTag& InputTag);
	void AbilityInputTagReleased(const FGameplayTag& InputTag);

private:
	void ActivateFromInput(const FGameplayAbilitySpec& Spec, const FGameplayTag& InputTag);
};
