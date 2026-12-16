#pragma once

#include "Abilities/GameplayAbility.h"
#include "NetDemoGameplayAbility.generated.h"

/**
 * A gameplay effect and the numbers it is applied with. One effect asset (damage, stun, slow) serves every ability; what
 * differs between abilities is written in the ability, next to the rest of its settings.
 */
USTRUCT(BlueprintType)
struct FNetDemoEffectToApply
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Effect")
	TSubclassOf<UGameplayEffect> Effect;

	/**
	 * Values for the effect's SetByCaller magnitudes, by tag. The engine logs an error for a modifier whose value is missing,
	 * but a missing duration becomes one second without a word.
	 */
	UPROPERTY(EditAnywhere, Category = "Effect", meta = (Categories = "Data"))
	TMap<FGameplayTag, float> Magnitudes;
};

/**
 * Base class of the project's abilities. It adds two things to UGameplayAbility. An ability may attach data gathered on the
 * owning client (aim direction, hit targets) to its activation request, so the request and its data travel in one reliable
 * RPC and can never arrive apart. And effects are shared: an ability applies them with numbers of its own, the cooldown included.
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
	 * True for an ability that has to start in the same character move on the client and on the server: one that moves the
	 * character. In the "after" mode its activation request then travels inside the moves, and the server does not act on the
	 * RPC (UNetDemoAbilitySystemComponent). Of the payload only EventMagnitude fits into a move.
	 */
	virtual bool ShouldSendActivationInMoves() const { return false; }

	/** The cooldown is found by the ability's own tags; the shared cooldown effect grants none by itself. */
	virtual const FGameplayTagContainer* GetCooldownTags() const override;

	/** Applies the shared cooldown effect with this ability's duration and tags. Predicted by the owning client, like the stock one. */
	virtual void ApplyCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo) const override;

protected:
	/** Makes the effect ready to be applied by this ability, with its numbers filled in. Invalid when no effect is set. */
	FGameplayEffectSpecHandle MakeEffectSpec(const FNetDemoEffectToApply& EffectToApply, const FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) const;

private:
	/** How long the cooldown lasts. Used only when the ability has a cooldown effect. */
	UPROPERTY(EditDefaultsOnly, Category = "Cooldowns", meta = (ClampMin = "0.0", Units = "s"))
	float CooldownDuration = 0.f;

	/** The owner has these tags while the ability cools down. */
	UPROPERTY(EditDefaultsOnly, Category = "Cooldowns", meta = (Categories = "Cooldown"))
	FGameplayTagContainer CooldownTags;
};
