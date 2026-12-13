#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_Dash.generated.h"

/**
 * Dash: moves the character a fixed distance in a straight line with a Root Motion Source.
 * Starts on the owning client at once (prediction) and on the server when the activation request arrives; the request
 * carries the direction the client chose. Other clients do not run the ability: they receive the replicated root motion task.
 * This is the stock way to build a movement ability with GAS, and the one whose behaviour on a bad network the project measures.
 */
UCLASS(Abstract)
class UNetDemoAbility_Dash : public UNetDemoGameplayAbility
{
	GENERATED_BODY()

public:
	virtual bool MakeActivationPayload(const FGameplayAbilityActorInfo& ActorInfo, FGameplayEventData& OutPayload) const override;

protected:
	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;

private:
	UFUNCTION()
	void OnDashFinished();

	UPROPERTY(EditDefaultsOnly, Category = "Dash", meta = (ClampMin = "0.0", Units = "cm"))
	float Distance = 600.f;

	UPROPERTY(EditDefaultsOnly, Category = "Dash", meta = (ClampMin = "0.05", Units = "s"))
	float Duration = 0.25f;

	/** The dash is much faster than running; when it ends the character keeps at most this speed. */
	UPROPERTY(EditDefaultsOnly, Category = "Dash", meta = (ClampMin = "0.0", Units = "cm/s"))
	float SpeedLimitOnFinish = 500.f;
};
