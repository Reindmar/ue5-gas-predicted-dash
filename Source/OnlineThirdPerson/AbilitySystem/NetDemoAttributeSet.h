#pragma once

#include "AbilitySystemComponent.h"
#include "AttributeSet.h"
#include "NetDemoAttributeSet.generated.h"

/**
 * Holds the character's attributes and keeps them inside their valid ranges.
 * Instant and periodic effects change base values on the server only (PostGameplayEffectExecute); clients receive
 * the result by replication and re-apply their own predicted modifiers on top of it.
 * Created as a subobject of ANetDemoCharacter; the ability system component picks it up by itself.
 * Every attribute starts at zero: the numbers live in the start-up effect of the ability set, not in code.
 * That effect must set a maximum before the value it limits: a value set first would be clamped to the still-zero maximum.
 */
UCLASS(MinimalAPI)
class UNetDemoAttributeSet : public UAttributeSet
{
	GENERATED_BODY()

public:
	ATTRIBUTE_ACCESSORS_BASIC(UNetDemoAttributeSet, Health)
	ATTRIBUTE_ACCESSORS_BASIC(UNetDemoAttributeSet, MaxHealth)
	ATTRIBUTE_ACCESSORS_BASIC(UNetDemoAttributeSet, Stamina)
	ATTRIBUTE_ACCESSORS_BASIC(UNetDemoAttributeSet, MaxStamina)
	ATTRIBUTE_ACCESSORS_BASIC(UNetDemoAttributeSet, MoveSpeed)
	ATTRIBUTE_ACCESSORS_BASIC(UNetDemoAttributeSet, Damage)
	ATTRIBUTE_ACCESSORS_BASIC(UNetDemoAttributeSet, Healing)

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const override;
	virtual void PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue) override;
	virtual bool PreGameplayEffectExecute(FGameplayEffectModCallbackData& Data) override;
	virtual void PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data) override;

private:
	UFUNCTION()
	void OnRep_Health(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_MaxHealth(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_Stamina(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_MaxStamina(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_MoveSpeed(const FGameplayAttributeData& OldValue);

	/** Health and stamina stay between zero and their maximum, both the base value and the value with modifiers. */
	void ClampToRange(const FGameplayAttribute& Attribute, float& Value) const;

	/**
	 * Server only. Sends EventTag to the owner's ability system when Value has just reached zero, so that an ability
	 * listening for it (death, exhaustion) starts. bDepleted remembers that the event for this trip to zero went out.
	 */
	void SendEventIfDepleted(float Value, bool& bDepleted, const FGameplayTag& EventTag,
		const FGameplayEffectModCallbackData& Data);

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_Health, Category = "Attributes", meta = (AllowPrivateAccess = "true"))
	FGameplayAttributeData Health;

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxHealth, Category = "Attributes", meta = (AllowPrivateAccess = "true"))
	FGameplayAttributeData MaxHealth;

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_Stamina, Category = "Attributes", meta = (AllowPrivateAccess = "true"))
	FGameplayAttributeData Stamina;

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxStamina, Category = "Attributes",
		meta = (AllowPrivateAccess = "true"))
	FGameplayAttributeData MaxStamina;

	/** Ground speed in cm/s before the sprint multiplier. Read by UNetDemoCharacterMovementComponent on client and server. */
	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MoveSpeed, Category = "Attributes", meta = (AllowPrivateAccess = "true"))
	FGameplayAttributeData MoveSpeed;

	/**
	 * Meta attributes: an effect writes the incoming amount here and PostGameplayEffectExecute turns it into a Health change.
	 * They exist only for the duration of one effect execution on the server, so they are not replicated.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Attributes", meta = (AllowPrivateAccess = "true"))
	FGameplayAttributeData Damage;

	UPROPERTY(BlueprintReadOnly, Category = "Attributes", meta = (AllowPrivateAccess = "true"))
	FGameplayAttributeData Healing;

	/**
	 * One event per trip to zero: periodic effects would otherwise re-send it on every tick.
	 * True from the start because the attributes start at zero; the start-up effect that fills them clears the flags.
	 */
	bool bHealthDepleted = true;
	bool bStaminaDepleted = true;
};
