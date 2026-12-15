#include "Character/NetDemoCharacterMovementComponent.h"

#include "AbilitySystem/NetDemoAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GameFramework/Character.h"
#include "NetDemoGameplayTags.h"

/**
 * A saved move that also remembers the sprint request and the ability request it carries, so both are sent to the server
 * and the sprint request survives replays after corrections. Saved moves exist only on the owning client.
 */
class FNetDemoSavedMove final : public FSavedMove_Character
{
public:
	virtual void Clear() override
	{
		FSavedMove_Character::Clear();
		bSavedWantsToSprint = false;
		AbilityRequest = FNetDemoMoveAbilityRequest();
	}

	virtual void SetMoveFor(ACharacter* Character, float InDeltaTime, FVector const& NewAccel, FNetworkPredictionData_Client_Character& ClientData) override
	{
		FSavedMove_Character::SetMoveFor(Character, InDeltaTime, NewAccel, ClientData);

		const UNetDemoCharacterMovementComponent* Movement = CastChecked<UNetDemoCharacterMovementComponent>(Character->GetCharacterMovement());
		bSavedWantsToSprint = Movement->bWantsToSprint;
		AbilityRequest = Movement->UnconfirmedAbilityRequest;
	}

	/**
	 * The base class refuses to combine moves whose flags differ, so a sprint change always starts a new move.
	 * The second flag says that the move carries an ability request; FNetDemoNetworkMoveData reads it to know whether
	 * the request follows in the packet.
	 */
	virtual uint8 GetCompressedFlags() const override
	{
		uint8 Flags = FSavedMove_Character::GetCompressedFlags();
		if (bSavedWantsToSprint)
		{
			Flags |= FLAG_Custom_0;
		}
		if (AbilityRequest.IsValid())
		{
			Flags |= FLAG_Custom_1;
		}
		return Flags;
	}

	FNetDemoMoveAbilityRequest AbilityRequest;

private:
	uint8 bSavedWantsToSprint : 1 = false;
};

/**
 * One move as it is written into a packet on the owning client and read out of it on the server: the engine's fields
 * plus the ability request, when the move has one.
 */
struct FNetDemoNetworkMoveData final : public FCharacterNetworkMoveData
{
	virtual void ClientFillNetworkMoveData(const FSavedMove_Character& ClientMove, ENetworkMoveType MoveType) override
	{
		FCharacterNetworkMoveData::ClientFillNetworkMoveData(ClientMove, MoveType);
		AbilityRequest = static_cast<const FNetDemoSavedMove&>(ClientMove).AbilityRequest;
	}

	virtual bool Serialize(UCharacterMovementComponent& CharacterMovement, FArchive& Ar, UPackageMap* PackageMap, ENetworkMoveType MoveType) override
	{
		if (!FCharacterNetworkMoveData::Serialize(CharacterMovement, Ar, PackageMap, MoveType))
		{
			return false;
		}

		// This struct is reused for every packet. Nothing read from an earlier packet may survive into this one, even
		// when a modified client sets the flag and then sends a key marked as absent.
		if (Ar.IsLoading())
		{
			AbilityRequest = FNetDemoMoveAbilityRequest();
		}

		// The flag already says whether a request follows, so a move without one does not grow by a single bit.
		if (CompressedMoveFlags & FSavedMove_Character::FLAG_Custom_1)
		{
			// The key is written by its own function, as in the activation RPC: on the server it also notes which
			// connection the key came from, and the key is later confirmed to that connection only.
			bool bKeySerialized = true;
			Ar << AbilityRequest.AbilityHandle;
			AbilityRequest.PredictionKey.NetSerialize(Ar, PackageMap, bKeySerialized);
			Ar << AbilityRequest.EventMagnitude;
		}
		return !Ar.IsError();
	}

	FNetDemoMoveAbilityRequest AbilityRequest;
};

/**
 * The three moves one packet can hold (the new one, one the client held back, an old important one), each able to hold
 * an ability request. The movement component owns one container: the owning client fills it before a packet is
 * written, the server reads every incoming packet into it.
 */
struct FNetDemoNetworkMoveDataContainer final : public FCharacterNetworkMoveDataContainer
{
	FNetDemoNetworkMoveDataContainer()
	{
		NewMoveData = &MoveData[0];
		PendingMoveData = &MoveData[1];
		OldMoveData = &MoveData[2];
	}

private:
	FNetDemoNetworkMoveData MoveData[3];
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

UNetDemoCharacterMovementComponent::UNetDemoCharacterMovementComponent()
	: MoveDataContainer(MakeUnique<FNetDemoNetworkMoveDataContainer>())
{
	SetNetworkMoveDataContainer(*MoveDataContainer);
}

void UNetDemoCharacterMovementComponent::SetSprintInput(bool bNewWantsToSprint)
{
	bWantsToSprint = bNewWantsToSprint;
}

void UNetDemoCharacterMovementComponent::SendAbilityRequestInMoves(const FNetDemoMoveAbilityRequest& Request)
{
	UnconfirmedAbilityRequest = Request;
}

void UNetDemoCharacterMovementComponent::ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData)
{
	// The request is handed over before the move is simulated, so what the ability starts (a dash's root motion) already
	// acts in this move. The time step of a move also covers the moves lost right before it, up to the engine's cap on
	// one step. For a lost move of the dash itself that keeps the server's dash as long as the client's. For a move lost
	// just before the dash it makes the server start the dash that much earlier than the client did; the RPC path has
	// the same flaw.
	const FNetDemoMoveAbilityRequest& Request = static_cast<const FNetDemoNetworkMoveData&>(MoveData).AbilityRequest;
	if (Request.IsValid())
	{
		OnAbilityRequestReceived.ExecuteIfBound(Request);
	}

	Super::ServerMove_PerformMovement(MoveData);
}

void UNetDemoCharacterMovementComponent::ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse)
{
	Super::ClientHandleMoveResponse(MoveResponse);

	// The server answers a move only after reading it, so once the answered move is one that carried the request,
	// repeating the request can stop.
	const FNetworkPredictionData_Client_Character* ClientData = GetPredictionData_Client_Character();
	const FNetDemoSavedMove* AnsweredMove = ClientData ? static_cast<const FNetDemoSavedMove*>(ClientData->LastAckedMove.Get()) : nullptr;
	if (AnsweredMove && AnsweredMove->AbilityRequest.IsValid()
		&& AnsweredMove->AbilityRequest.PredictionKey == UnconfirmedAbilityRequest.PredictionKey)
	{
		UnconfirmedAbilityRequest = FNetDemoMoveAbilityRequest();
	}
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
		OnPositionCorrected.Broadcast(*this, FVector::Dist(LocationBeforeCorrection, UpdatedComponent->GetComponentLocation()), PendingCorrectionError);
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

	// The engine has just made the corrected move the last acknowledged one; it still remembers where the client ended it.
	PendingCorrectionError = ClientData.LastAckedMove.IsValid() ? FVector::Dist(ClientData.LastAckedMove->SavedLocation, NewLocation) : 0.f;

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
