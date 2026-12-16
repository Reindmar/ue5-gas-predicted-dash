#pragma once

#include "AbilitySystemInterface.h"
#include "GameFramework/Character.h"
#include "GameplayTagContainer.h"
#include "NetDemoCharacter.generated.h"

class UCameraComponent;
class UInputAction;
class UInputMappingContext;
class UNetDemoAbilitySet;
class UNetDemoAbilitySystemComponent;
class UNetDemoAttributeSet;
class UNetDemoDeathComponent;
class UNetDemoInputConfig;
class USpringArmComponent;
struct FInputActionValue;

/**
 * The player's pawn. Hosts the ability system component with its attribute set, and binds Enhanced Input to movement and
 * to ability input tags.
 * Exists on the server and on every client. Abilities are granted on the server; input handlers run on the owning client.
 */
UCLASS(Abstract, MinimalAPI)
class ANetDemoCharacter : public ACharacter, public IAbilitySystemInterface
{
	GENERATED_BODY()

public:
	explicit ANetDemoCharacter(const FObjectInitializer& ObjectInitializer);

	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

	const UNetDemoInputConfig* GetAbilityInputConfig() const { return AbilityInputConfig; }

protected:
	virtual void BeginPlay() override;
	virtual void NotifyControllerChanged() override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	virtual bool CanJumpInternal_Implementation() const override;

private:
	void Input_Move(const FInputActionValue& Value);
	void Input_Look(const FInputActionValue& Value);
	void Input_AbilityPressed(FGameplayTag InputTag);
	void Input_AbilityReleased(FGameplayTag InputTag);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USpringArmComponent> CameraBoom;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UCameraComponent> FollowCamera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UNetDemoAbilitySystemComponent> AbilitySystemComponent;

	/** The ability system finds attribute sets among its owner's subobjects, so creating it here is all the wiring needed. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UNetDemoAttributeSet> AttributeSet;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UNetDemoDeathComponent> DeathComponent;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputMappingContext> InputMapping;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> MoveAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> LookAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> JumpAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UNetDemoInputConfig> AbilityInputConfig;

	/** Abilities and start-up effects given to the character by the server when it spawns. */
	UPROPERTY(EditDefaultsOnly, Category = "Abilities")
	TObjectPtr<UNetDemoAbilitySet> AbilitySet;
};
