#include "Character/NetDemoCharacterMovementComponent.h"

#include "AbilitySystem/NetDemoAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GameFramework/Character.h"
#include "NetDemoGameplayTags.h"

/**
 * A saved move that also remembers the sprint request, so the request is sent to the server and survives replays after
 * corrections. Saved moves exist only on the owning client.
 */
class FNetDemoSavedMove final : public FSavedMove_Character
{
public:
	virtual void Clear() override
	{
		FSavedMove_Character::Clear();
		bSavedWantsToSprint = false;
	}

	virtual void SetMoveFor(ACharacter* Character, float InDeltaTime, FVector const& NewAccel, FNetworkPredictionData_Client_Character& ClientData) override
	{
		FSavedMove_Character::SetMoveFor(Character, InDeltaTime, NewAccel, ClientData);

		const UNetDemoCharacterMovementComponent* Movement = CastChecked<UNetDemoCharacterMovementComponent>(Character->GetCharacterMovement());
		bSavedWantsToSprint = Movement->bWantsToSprint;
	}

	/** The base class refuses to combine moves whose flags differ, so a sprint change always starts a new move. */
	virtual uint8 GetCompressedFlags() const override
	{
		uint8 Flags = FSavedMove_Character::GetCompressedFlags();
		if (bSavedWantsToSprint)
		{
			Flags |= FLAG_Custom_0;
		}
		return Flags;
	}

private:
	uint8 bSavedWantsToSprint : 1 = false;
};

/** Owning client only: makes the movement component allocate FNetDemoSavedMove instead of the stock saved move. */
class FNetDemoNetworkPredictionData_Client final : public FNetworkPredictionData_Client_Character
{
public:
	explicit FNetDemoNetworkPredictionData_Client(const UCharacterMovementComponent& ClientMovement)
		: FNetworkPredictionData_Client_Character(ClientMovement)
	{
	}

	virtual FSavedMovePtr AllocateNewMove() override
	{
		return FSavedMovePtr(new FNetDemoSavedMove());
	}
};

UNetDemoCharacterMovementComponent::FOnRootMotionStarted UNetDemoCharacterMovementComponent::OnRootMotionStarted;
UNetDemoCharacterMovementComponent::FOnLeftGround UNetDemoCharacterMovementComponent::OnLeftGround;
UNetDemoCharacterMovementComponent::FOnPositionCorrected UNetDemoCharacterMovementComponent::OnPositionCorrected;

void UNetDemoCharacterMovementComponent::SetSprintInput(bool bNewWantsToSprint)
{
	bWantsToSprint = bNewWantsToSprint;
}

bool UNetDemoCharacterMovementComponent::IsSprinting() const
{
	if (!bWantsToSprint || IsMovementBlocked())
	{
		return false;
	}

	const UAbilitySystemComponent* AbilitySystem = GetAbilitySystem();
	return !AbilitySystem || !AbilitySystem->HasAnyMatchingGameplayTags(SprintBlockedTags);
}

bool UNetDemoCharacterMovementComponent::IsMovementBlocked() const
{
	const UAbilitySystemComponent* AbilitySystem = GetAbilitySystem();
	return AbilitySystem && AbilitySystem->HasAnyMatchingGameplayTags(MovementBlockedTags);
}

float UNetDemoCharacterMovementComponent::GetMaxSpeed() const
{
	if (IsMovementBlocked())
	{
		return 0.f;
	}

	const UAbilitySystemComponent* AbilitySystem = GetAbilitySystem();
	if (!AbilitySystem || (MovementMode != MOVE_Walking && MovementMode != MOVE_Falling))
	{
		return Super::GetMaxSpeed();
	}

	const float MoveSpeed = AbilitySystem->GetNumericAttribute(UNetDemoAttributeSet::GetMoveSpeedAttribute());
	return IsSprinting() ? MoveSpeed * SprintSpeedMultiplier : MoveSpeed;
}

FNetworkPredictionData_Client* UNetDemoCharacterMovementComponent::GetPredictionData_Client() const
{
	if (!ClientPredictionData)
	{
		UNetDemoCharacterMovementComponent* MutableThis = const_cast<UNetDemoCharacterMovementComponent*>(this);
		MutableThis->ClientPredictionData = new FNetDemoNetworkPredictionData_Client(*this);
	}
	return ClientPredictionData;
}

void UNetDemoCharacterMovementComponent::UpdateFromCompressedFlags(uint8 Flags)
{
	Super::UpdateFromCompressedFlags(Flags);

	// Called on the server for each received move, and on the client for each move replayed after a correction.
	bWantsToSprint = (Flags & FSavedMove_Character::FLAG_Custom_0) != 0;
}

bool UNetDemoCharacterMovementComponent::ClientUpdatePositionAfterServerUpdate()
{
	// Replaying saved moves overwrites the flag with what each old move held. Put the player's current request back
	// afterwards, the same way the engine restores bWantsToCrouch.
	const bool bRealWantsToSprint = bWantsToSprint;
	const bool bResult = Super::ClientUpdatePositionAfterServerUpdate();
	bWantsToSprint = bRealWantsToSprint;

	if (bCorrectionPending)
	{
		bCorrectionPending = false;
		OnPositionCorrected.Broadcast(*this, FVector::Dist(LocationBeforeCorrection, UpdatedComponent->GetComponentLocation()));
	}
	return bResult;
}

void UNetDemoCharacterMovementComponent::OnClientCorrectionReceived(FNetworkPredictionData_Client_Character& ClientData, float TimeStamp,
	FVector NewLocation, FVector NewVelocity, FMovementBaseInterfaceData* NewMovementBaseInterfaceData, FName NewBaseBoneName, bool bHasBase,
	bool bBaseRelativePosition, uint8 ServerMovementMode, FVector ServerGravityDirection)
{
	// The engine calls this before it moves the character to the server's position. The place it stood in is kept
	// until the replay (ClientUpdatePositionAfterServerUpdate) shows where the correction really leaves it.
	if (!bCorrectionPending)
	{
		bCorrectionPending = true;
		LocationBeforeCorrection = UpdatedComponent->GetComponentLocation();
	}

	Super::OnClientCorrectionReceived(ClientData, TimeStamp, NewLocation, NewVelocity, NewMovementBaseInterfaceData, NewBaseBoneName, bHasBase,
		bBaseRelativePosition, ServerMovementMode, ServerGravityDirection);
}

void UNetDemoCharacterMovementComponent::OnMovementUpdated(float DeltaSeconds, const FVector& OldLocation, const FVector& OldVelocity)
{
	Super::OnMovementUpdated(DeltaSeconds, OldLocation, OldVelocity);

	if (!CharacterOwner)
	{
		return;
	}

	// A replay after a correction runs old moves again; a Root Motion Source inside them is not a new start.
	if (!CharacterOwner->bClientUpdating)
	{
		const bool bRootMotionActive = CurrentRootMotion.HasActiveRootMotionSources();
		if (bRootMotionActive && !bRootMotionWasActive)
		{
			OnRootMotionStarted.Broadcast(*this);
		}
		bRootMotionWasActive = bRootMotionActive;
	}

	if (!CharacterOwner->HasAuthority())
	{
		return;
	}

	// The server mirrors the sprint state as a tag, so stamina effects follow what the character really does
	// and not whether some ability RPC has arrived yet.
	// Horizontal speed only: standing still or jumping on the spot with the key held is not sprinting.
	const bool bSprintingNow = IsSprinting() && Velocity.SizeSquared2D() > UE_KINDA_SMALL_NUMBER;
	if (bSprintingNow != bSprintTagPublished)
	{
		if (UAbilitySystemComponent* AbilitySystem = GetAbilitySystem())
		{
			AbilitySystem->SetLooseGameplayTagCount(NetDemoTags::State_Sprinting, bSprintingNow ? 1 : 0, EGameplayTagReplicationState::TagOnly);
			bSprintTagPublished = bSprintingNow;
		}
	}
}

void UNetDemoCharacterMovementComponent::OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode)
{
	Super::OnMovementModeChanged(PreviousMovementMode, PreviousCustomMode);

	// A replay after a correction runs old moves again and changes modes with them; that is not a new take-off.
	const bool bReplaying = CharacterOwner && CharacterOwner->bClientUpdating;
	if (!bReplaying && MovementMode == MOVE_Falling && PreviousMovementMode == MOVE_Walking)
	{
		OnLeftGround.Broadcast(*this);
	}
}

UAbilitySystemComponent* UNetDemoCharacterMovementComponent::GetAbilitySystem() const
{
	if (!CachedAbilitySystem.IsValid())
	{
		CachedAbilitySystem = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner());
	}
	return CachedAbilitySystem.Get();
}
