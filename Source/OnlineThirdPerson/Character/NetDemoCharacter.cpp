#include "Character/NetDemoCharacter.h"

#include "AbilitySystem/NetDemoAbilitySet.h"
#include "AbilitySystem/NetDemoAbilitySystemComponent.h"
#include "AbilitySystem/NetDemoAttributeSet.h"
#include "Animation/AnimInstance.h"
#include "Camera/CameraComponent.h"
#include "Character/NetDemoCharacterMovementComponent.h"
#include "Character/NetDemoDeathComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Input/NetDemoInputConfig.h"
#include "InputActionValue.h"

ANetDemoCharacter::ANetDemoCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UNetDemoCharacterMovementComponent>(ACharacter::CharacterMovementComponentName))
{
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.f);

	// The camera follows the controller; the body turns towards where it moves.
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	UCharacterMovementComponent* Movement = GetCharacterMovement();
	Movement->bOrientRotationToMovement = true;
	Movement->RotationRate = FRotator(0.f, 500.f, 0.f);
	Movement->JumpZVelocity = 500.f;
	Movement->AirControl = 0.35f;
	Movement->BrakingDecelerationWalking = 2000.f;
	Movement->BrakingDecelerationFalling = 1500.f;

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);
	CameraBoom->TargetArmLength = 400.f;
	CameraBoom->bUsePawnControlRotation = true;

	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	FollowCamera->bUsePawnControlRotation = false;

	AbilitySystemComponent = CreateDefaultSubobject<UNetDemoAbilitySystemComponent>(TEXT("AbilitySystemComponent"));
	AttributeSet = CreateDefaultSubobject<UNetDemoAttributeSet>(TEXT("AttributeSet"));
	DeathComponent = CreateDefaultSubobject<UNetDemoDeathComponent>(TEXT("DeathComponent"));
}

UAbilitySystemComponent* ANetDemoCharacter::GetAbilitySystemComponent() const
{
	return AbilitySystemComponent;
}

void ANetDemoCharacter::BeginPlay()
{
	Super::BeginPlay();

	// Animation never moves the capsule. Root motion inside a montage is taken out of the pose and dropped, so the
	// movement component stays the only thing that moves the character, on every machine alike.
	if (UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance())
	{
		AnimInstance->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	}

	if (HasAuthority())
	{
		// Activation requests that the owning client sends inside its moves go from movement to the ability system.
		// The character connects the two, so movement keeps knowing nothing about this project's ability system.
		CastChecked<UNetDemoCharacterMovementComponent>(GetCharacterMovement())->OnAbilityRequestReceived.BindUObject(
			AbilitySystemComponent.Get(), &UNetDemoAbilitySystemComponent::ServeActivationRequestFromMove);

		if (AbilitySet)
		{
			AbilitySet->GiveToAbilitySystem(*AbilitySystemComponent);
		}
	}
}

void ANetDemoCharacter::NotifyControllerChanged()
{
	Super::NotifyControllerChanged();

	// Runs on the server and on the owning client every time the controller changes: possession, unpossession, client restart.
	// The ability system caches the controller to tell the local player from a remote one, so the cache is rebuilt here.
	AbilitySystemComponent->RefreshAbilityActorInfo();

	const APlayerController* PlayerController = Cast<APlayerController>(GetController());
	if (PlayerController && PlayerController->IsLocalController() && InputMapping)
	{
		if (UEnhancedInputLocalPlayerSubsystem* InputSubsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PlayerController->GetLocalPlayer()))
		{
			InputSubsystem->AddMappingContext(InputMapping, 0);
		}
	}
}

void ANetDemoCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	UEnhancedInputComponent* Input = CastChecked<UEnhancedInputComponent>(PlayerInputComponent);

	if (MoveAction)
	{
		Input->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ANetDemoCharacter::Input_Move);
	}
	if (LookAction)
	{
		Input->BindAction(LookAction, ETriggerEvent::Triggered, this, &ANetDemoCharacter::Input_Look);
	}
	if (JumpAction)
	{
		Input->BindAction(JumpAction, ETriggerEvent::Started, this, &ACharacter::Jump);
		Input->BindAction(JumpAction, ETriggerEvent::Completed, this, &ACharacter::StopJumping);
	}

	if (AbilityInputConfig)
	{
		for (const FNetDemoInputAction& Action : AbilityInputConfig->AbilityInputActions)
		{
			if (Action.InputAction && Action.InputTag.IsValid())
			{
				Input->BindAction(Action.InputAction, ETriggerEvent::Started, this, &ANetDemoCharacter::Input_AbilityPressed, Action.InputTag);
				Input->BindAction(Action.InputAction, ETriggerEvent::Completed, this, &ANetDemoCharacter::Input_AbilityReleased, Action.InputTag);
			}
		}
	}
}

bool ANetDemoCharacter::CanJumpInternal_Implementation() const
{
	// Jumping travels to the server as a move flag, so this check must give the same answer on both sides.
	const UNetDemoCharacterMovementComponent* Movement = CastChecked<UNetDemoCharacterMovementComponent>(GetCharacterMovement());
	return Super::CanJumpInternal_Implementation() && !Movement->IsMovementBlocked();
}

void ANetDemoCharacter::Input_Move(const FInputActionValue& Value)
{
	if (!GetController())
	{
		return;
	}

	const FVector2D MoveAxis = Value.Get<FVector2D>();
	const FRotator YawRotation(0.f, GetController()->GetControlRotation().Yaw, 0.f);
	const FRotationMatrix YawMatrix(YawRotation);

	AddMovementInput(YawMatrix.GetUnitAxis(EAxis::X), MoveAxis.Y);
	AddMovementInput(YawMatrix.GetUnitAxis(EAxis::Y), MoveAxis.X);
}

void ANetDemoCharacter::Input_Look(const FInputActionValue& Value)
{
	const FVector2D LookAxis = Value.Get<FVector2D>();
	AddControllerYawInput(LookAxis.X);
	AddControllerPitchInput(LookAxis.Y);
}

void ANetDemoCharacter::Input_AbilityPressed(FGameplayTag InputTag)
{
	AbilitySystemComponent->AbilityInputTagPressed(InputTag);
}

void ANetDemoCharacter::Input_AbilityReleased(FGameplayTag InputTag)
{
	AbilitySystemComponent->AbilityInputTagReleased(InputTag);
}
