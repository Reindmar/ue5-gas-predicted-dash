#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_TraceAttack.generated.h"

class UAnimMontage;
class UGameplayEffect;

/**
 * Attack along the aim line: the owning client finds the target, the server checks the claim and applies the effects.
 * The target travels inside the activation request. The client predicts only the action itself (animation, cost,
 * cooldown); the target's attributes change when the server applies the effects, so a hit the server rejects is never shown.
 * One class covers melee and ranged attacks: range, radius and effects are set per ability asset.
 * If the packet with the activation request is lost, the request is resent about one round trip later and the hit lands
 * that much later; the server then judges the target by where both characters stand at that moment.
 */
UCLASS(Abstract)
class UNetDemoAbility_TraceAttack : public UNetDemoGameplayAbility
{
	GENERATED_BODY()

public:
	virtual bool MakeActivationPayload(const FGameplayAbilityActorInfo& ActorInfo, FGameplayEventData& OutPayload) const override;

protected:
	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;

private:
	/** Owning client: the first character on the aim line that passes CanHitTarget. */
	const AActor* FindTarget(const FGameplayAbilityActorInfo& ActorInfo) const;

	/**
	 * Whether the target is alive, near enough and not behind a wall, judged from where this machine sees both characters.
	 * The client uses it to pick a target, the server to check the target the client named.
	 */
	bool CanHitTarget(const AActor& Attacker, const AActor& Target) const;

	UFUNCTION()
	void OnActionFinished();

	UPROPERTY(EditDefaultsOnly, Category = "Attack", meta = (ClampMin = "0.0", Units = "cm"))
	float Range = 250.f;

	/** Thickness of the aim line. */
	UPROPERTY(EditDefaultsOnly, Category = "Attack", meta = (ClampMin = "1.0", Units = "cm"))
	float TraceRadius = 40.f;

	/**
	 * Extra distance the server accepts on top of the range. The client aims at where it sees the target, and with lag
	 * that is where the target was a moment ago; without this slack fair hits on a moving target would be rejected.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Attack", meta = (ClampMin = "0.0", Units = "cm"))
	float ServerRangeTolerance = 200.f;

	/** Applied by the server to the target, in this order. */
	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	TArray<TSubclassOf<UGameplayEffect>> TargetEffects;

	/** How long the ability stays active. It cannot be activated again until then. */
	UPROPERTY(EditDefaultsOnly, Category = "Attack", meta = (ClampMin = "0.05", Units = "s"))
	float ActionDuration = 0.4f;

	/** Optional animation. It never moves the character: ANetDemoCharacter tells its animation to drop root motion. */
	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	TObjectPtr<UAnimMontage> Montage;
};
