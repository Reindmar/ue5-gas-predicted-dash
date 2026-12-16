#include "AbilitySystem/Abilities/NetDemoAbility_TraceAttack.h"

#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"
#include "Abilities/Tasks/AbilityTask_WaitDelay.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimMontage.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameplayEffect.h"
#include "NetDemoGameplayTags.h"

bool UNetDemoAbility_TraceAttack::MakeActivationPayload(const FGameplayAbilityActorInfo& ActorInfo,
	FGameplayEventData& OutPayload) const
{
	// An attack that finds nobody still happens: the swing, the cost and the cooldown.
	OutPayload.Target = FindTarget(ActorInfo);
	return true;
}

void UNetDemoAbility_TraceAttack::ActivateAbility(const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	if (Montage)
	{
		UAbilityTask_PlayMontageAndWait* MontageTask =
			UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(this, NAME_None, Montage);
		MontageTask->ReadyForActivation();
	}

	const AActor* Attacker = ActorInfo->AvatarActor.Get();
	const AActor* Target = TriggerEventData ? TriggerEventData->Target.Get() : nullptr;
	if (HasAuthority(&ActivationInfo) && Attacker && Target && CanHitTarget(*Attacker, *Target))
	{
		UAbilitySystemComponent* TargetAbilitySystem = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target);
		for (const FNetDemoEffectToApply& EffectToApply : TargetEffects)
		{
			const FGameplayEffectSpecHandle Spec = MakeEffectSpec(EffectToApply, Handle, ActorInfo, ActivationInfo);
			if (Spec.IsValid())
			{
				ActorInfo->AbilitySystemComponent->ApplyGameplayEffectSpecToTarget(*Spec.Data, TargetAbilitySystem);
			}
		}
	}

	// The ability ends on a timer and not on the animation: a dedicated server may not advance animations at all.
	UAbilityTask_WaitDelay* DelayTask = UAbilityTask_WaitDelay::WaitDelay(this, ActionDuration);
	DelayTask->OnFinish.AddDynamic(this, &UNetDemoAbility_TraceAttack::OnActionFinished);
	DelayTask->ReadyForActivation();
}

const AActor* UNetDemoAbility_TraceAttack::FindTarget(const FGameplayAbilityActorInfo& ActorInfo) const
{
	const AActor* Attacker = ActorInfo.AvatarActor.Get();
	const APlayerController* PlayerController = ActorInfo.PlayerController.Get();
	if (!Attacker || !PlayerController)
	{
		return nullptr;
	}

	FVector ViewLocation;
	FRotator ViewRotation;
	PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
	const FVector ViewDirection = ViewRotation.Vector();

	// The line follows the crosshair but starts level with the character, not at the camera behind it:
	// range is measured from the character, and nobody standing between camera and character can be picked.
	const double DistanceToAttacker = FVector::DotProduct(Attacker->GetActorLocation() - ViewLocation, ViewDirection);
	const FVector Start = ViewLocation + ViewDirection * DistanceToAttacker;
	const FVector End = Start + ViewDirection * Range;

	const FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(NetDemoAttackTrace), false, Attacker);
	TArray<FHitResult> Hits;
	Attacker->GetWorld()->SweepMultiByObjectType(Hits, Start, End, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
		FCollisionShape::MakeSphere(TraceRadius), QueryParams);

	// Hits come sorted by distance; the first one the server would accept is the target.
	for (const FHitResult& Hit : Hits)
	{
		const AActor* Candidate = Hit.GetActor();
		if (Candidate && CanHitTarget(*Attacker, *Candidate))
		{
			return Candidate;
		}
	}
	return nullptr;
}

bool UNetDemoAbility_TraceAttack::CanHitTarget(const AActor& Attacker, const AActor& Target) const
{
	const UAbilitySystemComponent* TargetAbilitySystem = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Target);
	if (&Target == &Attacker || !TargetAbilitySystem || TargetAbilitySystem->HasMatchingGameplayTag(NetDemoTags::State_Dead))
	{
		return false;
	}

	// The server does not repeat the client's trace: by now both characters stand elsewhere. It only refuses
	// what could not have been a fair hit: a target too far away or behind a wall. The direction of aim is not checked.
	const float MaxDistance = Range + TraceRadius + ServerRangeTolerance;
	if (FVector::DistSquared(Attacker.GetActorLocation(), Target.GetActorLocation()) > FMath::Square(MaxDistance))
	{
		return false;
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(NetDemoAttackLineOfSight), false, &Attacker);
	QueryParams.AddIgnoredActor(&Target);
	return !Attacker.GetWorld()->LineTraceTestByChannel(Attacker.GetActorLocation(), Target.GetActorLocation(),
		ECC_Visibility, QueryParams);
}

void UNetDemoAbility_TraceAttack::OnActionFinished()
{
	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, false);
}
