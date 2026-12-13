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

	void AbilityInputTagPressed(const FGameplayTag& InputTag);
	void AbilityInputTagReleased(const FGameplayTag& InputTag);

private:
	void ActivateFromInput(const FGameplayAbilitySpec& Spec, const FGameplayTag& InputTag);
};
