#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_Dash.generated.h"

/**
 * Dash: moves the character a fixed distance in a straight line with a Root Motion Source, the stock way in GAS.
 * Runs on the owning client at once (prediction) and on the server when the request arrives. Other clients do not run the
 * ability: they receive the replicated root motion task.
 * The ability is the same in both modes of the project. How its request reaches the server, and what happens when packets are
 * lost, is the business of UNetDemoCharacterMovementComponent.
 */
UCLASS(Abstract)
class UNetDemoAbility_Dash : public UNetDemoGameplayAbility
{
	GENERATED_BODY()

public:
	virtual bool MakeActivationPayload(const FGameplayAbilityActorInfo& ActorInfo, FGameplayEventData& OutPayload) const override;
	virtual bool ShouldSendActivationInMoves() const override { return true; }

protected:
	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;

private:
	UFUNCTION()
	void OnDashFinished();

	UPROPERTY(EditDefaultsOnly, Category = "Dash", meta = (ClampMin = "0.0", Units = "cm"))
	float Distance = 1500.f;

	UPROPERTY(EditDefaultsOnly, Category = "Dash", meta = (ClampMin = "0.05", Units = "s"))
	float Duration = 1.f;

	/** The dash is much faster than running; when it ends the character keeps at most this speed. */
	UPROPERTY(EditDefaultsOnly, Category = "Dash", meta = (ClampMin = "0.0", Units = "cm/s"))
	float SpeedLimitOnFinish = 500.f;
};
