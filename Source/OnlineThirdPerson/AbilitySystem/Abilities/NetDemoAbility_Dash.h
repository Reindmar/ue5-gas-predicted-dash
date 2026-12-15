#pragma once

#include "AbilitySystem/NetDemoGameplayAbility.h"
#include "NetDemoAbility_Dash.generated.h"

/**
 * Dash: moves the character a fixed distance in a straight line with a Root Motion Source.
 * Starts on the owning client at once (prediction) and on the server when the activation request arrives; the request
 * carries the direction the client chose. Other clients do not run the ability: they receive the replicated root motion task.
 * This is the stock way to build a movement ability with GAS, and the one whose behaviour on a bad network the project measures.
 * "Before" (netdemo.Mode 0): the request is a reliable RPC. If its packet is lost, it is resent only after the loss is
 * noticed, about one round trip later. By then the client's dash is over and its "ended" request waits right behind: the
 * server starts the dash and ends it in the same frame, takes the cost and the cooldown, moves nothing, and corrects the
 * client back to where the dash began.
 * "After" (netdemo.Mode 1): the request also rides in the character move that starts the dash and in the moves after
 * it, until the server has it. When a packet is lost, the server starts the dash from the next move that arrives, and
 * that move's time step covers the lost one.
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
	float Distance = 600.f;

	UPROPERTY(EditDefaultsOnly, Category = "Dash", meta = (ClampMin = "0.05", Units = "s"))
	float Duration = 0.25f;

	/** The dash is much faster than running; when it ends the character keeps at most this speed. */
	UPROPERTY(EditDefaultsOnly, Category = "Dash", meta = (ClampMin = "0.0", Units = "cm/s"))
	float SpeedLimitOnFinish = 500.f;
};
