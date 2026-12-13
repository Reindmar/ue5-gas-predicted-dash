#include "AbilitySystem/Abilities/NetDemoAbility_Dash.h"

#include "Abilities/Tasks/AbilityTask_ApplyRootMotionConstantForce.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/RootMotionSource.h"

bool UNetDemoAbility_Dash::MakeActivationPayload(const FGameplayAbilityActorInfo& ActorInfo, FGameplayEventData& OutPayload) const
{
	const ACharacter* Character = Cast<ACharacter>(ActorInfo.AvatarActor.Get());
	if (!Character)
	{
		return false;
	}

	// Dash where the player steers; without input, dash forward.
	const FVector Steering = Character->GetCharacterMovement()->GetCurrentAcceleration();
	const FVector Direction = Steering.IsNearlyZero() ? Character->GetActorForwardVector() : Steering;

	// One number is enough for a horizontal direction. Client and server both build the vector from this exact float,
	// so they dash along the same line.
	OutPayload.EventMagnitude = static_cast<float>(Direction.Rotation().Yaw);
	return true;
}

void UNetDemoAbility_Dash::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	// The yaw comes from the client; anything that is not a number falls back to the character's facing.
	FVector Direction = ActorInfo->AvatarActor->GetActorForwardVector();
	if (TriggerEventData && FMath::IsFinite(TriggerEventData->EventMagnitude))
	{
		Direction = FRotator(0.f, TriggerEventData->EventMagnitude, 0.f).Vector();
	}

	UAbilityTask_ApplyRootMotionConstantForce* DashTask = UAbilityTask_ApplyRootMotionConstantForce::ApplyRootMotionConstantForce(
		this, NAME_None, Direction, Distance / Duration, Duration, false, nullptr,
		ERootMotionFinishVelocityMode::ClampVelocity, FVector::ZeroVector, SpeedLimitOnFinish, false);
	DashTask->OnFinish.AddDynamic(this, &UNetDemoAbility_Dash::OnDashFinished);
	DashTask->ReadyForActivation();
}

void UNetDemoAbility_Dash::OnDashFinished()
{
	// Each side ends when its own copy of the source has run its full time; the server's copy advances only while the
	// client's moves arrive. The client also reports the end (reliable ServerEndAbility), and the server obeys that
	// report even when its own copy has not finished, or after a lost activation has not even moved the character yet.
	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, false);
}
