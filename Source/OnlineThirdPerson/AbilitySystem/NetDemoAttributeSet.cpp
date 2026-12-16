#include "AbilitySystem/NetDemoAttributeSet.h"

#include "GameplayEffectExtension.h"
#include "Net/UnrealNetwork.h"
#include "NetDemoGameplayTags.h"

void UNetDemoAttributeSet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	// REPNOTIFY_Always: the owning client may already hold the server's value as its own prediction,
	// and the notify must still run to rebuild the value from the new base plus predicted modifiers.
	DOREPLIFETIME_CONDITION_NOTIFY(UNetDemoAttributeSet, Health, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UNetDemoAttributeSet, MaxHealth, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UNetDemoAttributeSet, Stamina, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UNetDemoAttributeSet, MaxStamina, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UNetDemoAttributeSet, MoveSpeed, COND_None, REPNOTIFY_Always);
}

void UNetDemoAttributeSet::PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const
{
	Super::PreAttributeBaseChange(Attribute, NewValue);
	ClampToRange(Attribute, NewValue);
}

void UNetDemoAttributeSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
	Super::PreAttributeChange(Attribute, NewValue);
	ClampToRange(Attribute, NewValue);
}

void UNetDemoAttributeSet::ClampToRange(const FGameplayAttribute& Attribute, float& Value) const
{
	if (Attribute == GetHealthAttribute())
	{
		Value = FMath::Clamp(Value, 0.f, GetMaxHealth());
	}
	else if (Attribute == GetStaminaAttribute())
	{
		Value = FMath::Clamp(Value, 0.f, GetMaxStamina());
	}
}

bool UNetDemoAttributeSet::PreGameplayEffectExecute(FGameplayEffectModCallbackData& Data)
{
	if (!Super::PreGameplayEffectExecute(Data))
	{
		return false;
	}

	// Nothing changes the health of the dead: a heal over time may still be running on the body.
	const FGameplayAttribute& Attribute = Data.EvaluatedData.Attribute;
	const bool bChangesHealth = Attribute == GetDamageAttribute() || Attribute == GetHealingAttribute();
	return !(bChangesHealth && Data.Target.HasMatchingGameplayTag(NetDemoTags::State_Dead));
}

void UNetDemoAttributeSet::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data)
{
	Super::PostGameplayEffectExecute(Data);

	const FGameplayAttribute& Attribute = Data.EvaluatedData.Attribute;
	if (Attribute == GetDamageAttribute())
	{
		const float DamageDone = GetDamage();
		SetDamage(0.f);
		SetHealth(GetHealth() - DamageDone);
	}
	else if (Attribute == GetHealingAttribute())
	{
		const float HealingDone = GetHealing();
		SetHealing(0.f);
		SetHealth(GetHealth() + HealingDone);
	}

	SendEventIfDepleted(GetHealth(), bHealthDepleted, NetDemoTags::Event_Health_Depleted, Data);
	SendEventIfDepleted(GetStamina(), bStaminaDepleted, NetDemoTags::Event_Stamina_Depleted, Data);
}

void UNetDemoAttributeSet::OnRep_Health(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UNetDemoAttributeSet, Health, OldValue);
}

void UNetDemoAttributeSet::OnRep_MaxHealth(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UNetDemoAttributeSet, MaxHealth, OldValue);
}

void UNetDemoAttributeSet::OnRep_Stamina(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UNetDemoAttributeSet, Stamina, OldValue);
}

void UNetDemoAttributeSet::OnRep_MaxStamina(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UNetDemoAttributeSet, MaxStamina, OldValue);
}

void UNetDemoAttributeSet::OnRep_MoveSpeed(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UNetDemoAttributeSet, MoveSpeed, OldValue);
}

void UNetDemoAttributeSet::SendEventIfDepleted(float Value, bool& bDepleted, const FGameplayTag& EventTag,
	const FGameplayEffectModCallbackData& Data)
{
	const bool bWasDepleted = bDepleted;

	// Updated before the event goes out: the ability it starts may apply effects of its own, which brings
	// execution back here before HandleGameplayEvent returns.
	bDepleted = Value <= 0.f;
	if (!bDepleted || bWasDepleted)
	{
		return;
	}

	FGameplayEventData Payload;
	Payload.EventTag = EventTag;
	Payload.Instigator = Data.EffectSpec.GetEffectContext().GetOriginalInstigator();
	Payload.Target = GetOwningActor();
	Payload.ContextHandle = Data.EffectSpec.GetEffectContext();
	Payload.EventMagnitude = Data.EvaluatedData.Magnitude;

	Data.Target.HandleGameplayEvent(EventTag, &Payload);
}
