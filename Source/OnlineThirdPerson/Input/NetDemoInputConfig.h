#pragma once

#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "NetDemoInputConfig.generated.h"

class UInputAction;

/** One input action and the tag it stands for. */
USTRUCT(BlueprintType)
struct FNetDemoInputAction
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Input")
	TObjectPtr<const UInputAction> InputAction;

	UPROPERTY(EditAnywhere, Category = "Input", meta = (Categories = "InputTag"))
	FGameplayTag InputTag;
};

/**
 * Maps input actions to ability input tags. Abilities are granted with a tag, not with a key, so designers can rebind
 * keys or regroup abilities without touching code.
 * Read by ANetDemoCharacter on the owning client when it sets up input.
 */
UCLASS(BlueprintType, Const)
class UNetDemoInputConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Input", meta = (TitleProperty = "InputAction"))
	TArray<FNetDemoInputAction> AbilityInputActions;
};
