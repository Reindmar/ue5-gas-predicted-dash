#include "Character/NetDemoDeathComponent.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "NetDemoGameplayTags.h"

UNetDemoDeathComponent::UNetDemoDeathComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UNetDemoDeathComponent::BeginPlay()
{
	Super::BeginPlay();

	if (UAbilitySystemComponent* AbilitySystem = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner()))
	{
		AbilitySystem->RegisterGameplayTagEvent(NetDemoTags::State_Dead, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &UNetDemoDeathComponent::OnDeadTagChanged);

		// A character that is already dead when this machine first sees it.
		OnDeadTagChanged(NetDemoTags::State_Dead, AbilitySystem->GetTagCount(NetDemoTags::State_Dead));
	}
}

void UNetDemoDeathComponent::OnDeadTagChanged(const FGameplayTag Tag, int32 NewCount)
{
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	if (NewCount <= 0 || !Character)
	{
		return;
	}

	// The living walk through the body. Every machine does this when the tag reaches it, so for a moment
	// the server and a client can disagree about bumping into it.
	Character->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);

	// The ragdoll is only something to look at; a dedicated server skips it.
	if (GetNetMode() != NM_DedicatedServer)
	{
		USkeletalMeshComponent* Mesh = Character->GetMesh();
		Mesh->SetCollisionProfileName(TEXT("Ragdoll"));
		Mesh->SetSimulatePhysics(true);
	}
}
