#pragma once

#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Templates/SubclassOf.h"
#include "NetDemoAbilitySet.generated.h"

class UAbilitySystemComponent;
class UGameplayAbility;
class UGameplayEffect;

/** One granted ability and the input that activates it. */
USTRUCT(BlueprintType)
struct FNetDemoAbilitySet_Ability
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Ability")
	TSubclassOf<UGameplayAbility> Ability;

	/** Leave empty for abilities that are started by gameplay events instead of input. */
	UPROPERTY(EditAnywhere, Category = "Ability", meta = (Categories = "InputTag"))
	FGameplayTag InputTag;
};

/**
 * Lists the abilities and gameplay effects a character receives when it spawns.
 * The server applies it once per character (ANetDemoCharacter::BeginPlay); clients learn the result through the ability
 * system's normal replication.
 */
UCLASS(BlueprintType, Const)
class UNetDemoAbilitySet : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Server only. */
	void GiveToAbilitySystem(UAbilitySystemComponent& AbilitySystem) const;

private:
	UPROPERTY(EditAnywhere, Category = "Abilities", meta = (TitleProperty = "Ability"))
	TArray<FNetDemoAbilitySet_Ability> GrantedAbilities;

	/** Applied after the abilities, so an effect can already trigger a granted ability (stamina hitting zero, for example). */
	UPROPERTY(EditAnywhere, Category = "Effects")
	TArray<TSubclassOf<UGameplayEffect>> GrantedEffects;
};
