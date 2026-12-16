#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_Dash.generated.h"

/**
 * Dash: moves the character a fixed distance in a straight line with a Root Motion Source.
 * Starts on the owning client at once (prediction) and on the server when the activation request arrives; the request
 * carries the direction the client chose. Other clients do not run the ability: they receive the replicated root motion task.
 * This is the stock way to build a movement ability with GAS, and the one whose behaviour on a bad network the project measures.
 * "Before" (netdemo.Mode 0): the request is a reliable RPC. If its packet is lost, it is resent only after the loss is
 * noticed, about one round trip later. Until then the server simulates the client's moves without the dash and pulls the
 * client back; its own dash starts late and ends early, because the client reports the end of the dash when its own is over.
 * "After" (netdemo.Mode 1): the request rides in the character move that starts the dash and in the moves after it,
 * together with the client's time of the start, and the moves themselves are repeated while the dash lasts. Whatever
 * packet arrives first, the server starts the dash at that time and goes through the same moves; after a longer outage it
 * makes up for a limited part of the way. How this works is in UNetDemoCharacterMovementComponent; the dash itself is the
 * same in both modes.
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
