#include "Movement/NetDemoCharacterMoves.h"

#include "GameFramework/Character.h"
#include "Movement/NetDemoCharacterMovementComponent.h"
#include "Movement/NetDemoCorrections.h"

// ---------------------------------------------------------------------------------------------------------------------
// FNetDemoSavedMove
// ---------------------------------------------------------------------------------------------------------------------

void FNetDemoSavedMove::Clear()
{
	FSavedMove_Character::Clear();
	bWantsToSprint = false;
	AbilityRequest = FNetDemoMoveAbilityRequest();
}

void FNetDemoSavedMove::SetMoveFor(ACharacter* Character, float InDeltaTime, FVector const& NewAccel,
	FNetworkPredictionData_Client_Character& ClientData)
{
	FSavedMove_Character::SetMoveFor(Character, InDeltaTime, NewAccel, ClientData);

	const UNetDemoCharacterMovementComponent* Movement =
		CastChecked<UNetDemoCharacterMovementComponent>(Character->GetCharacterMovement());
	bWantsToSprint = Movement->GetSprintInput();
	AbilityRequest = Movement->GetUnansweredAbilityRequest();
}

uint8 FNetDemoSavedMove::GetCompressedFlags() const
{
	uint8 Flags = FSavedMove_Character::GetCompressedFlags();
	if (bWantsToSprint)
	{
		Flags |= SprintFlag;
	}
	if (AbilityRequest.IsValid())
	{
		Flags |= AbilityRequestFlag;
	}
	return Flags;
}

void FNetDemoSavedMove::PrepMoveFor(ACharacter* Character)
{
	if (!SavedRootMotion.HasActiveRootMotionSources())
	{
		NetDemoCorrections::EndEarlierRootMotion(*Character, *this);
	}
	FSavedMove_Character::PrepMoveFor(Character);
}

// ---------------------------------------------------------------------------------------------------------------------
// FNetDemoNetworkMoveData
// ---------------------------------------------------------------------------------------------------------------------

void FNetDemoNetworkMoveData::ClientFillNetworkMoveData(const FSavedMove_Character& ClientMove, ENetworkMoveType MoveType)
{
	FCharacterNetworkMoveData::ClientFillNetworkMoveData(ClientMove, MoveType);
	AbilityRequest = static_cast<const FNetDemoSavedMove&>(ClientMove).AbilityRequest;
}

bool FNetDemoNetworkMoveData::Serialize(UCharacterMovementComponent& CharacterMovement, FArchive& Ar,
	UPackageMap* PackageMap, ENetworkMoveType MoveType)
{
	if (!FCharacterNetworkMoveData::Serialize(CharacterMovement, Ar, PackageMap, MoveType))
	{
		return false;
	}

	// The struct is reused for every packet. Nothing of an earlier packet may survive into this one, even when a modified
	// client sets the flag and then sends a key marked as absent.
	if (Ar.IsLoading())
	{
		AbilityRequest = FNetDemoMoveAbilityRequest();
	}

	// The flag already says whether a request follows, so a move without one does not grow by a single bit.
	if (CompressedMoveFlags & FNetDemoSavedMove::AbilityRequestFlag)
	{
		// The key is written by its own function, as in the activation RPC: on the server it also notes which connection
		// the key came from, and the key is later confirmed to that connection only.
		bool bKeySerialized = true;
		Ar << AbilityRequest.AbilityHandle;
		AbilityRequest.PredictionKey.NetSerialize(Ar, PackageMap, bKeySerialized);
		Ar << AbilityRequest.EventMagnitude;
		Ar << AbilityRequest.StartTimeStamp;
	}
	return !Ar.IsError();
}

// ---------------------------------------------------------------------------------------------------------------------
// FNetDemoNetworkMoveDataContainer
// ---------------------------------------------------------------------------------------------------------------------

FNetDemoNetworkMoveDataContainer::FNetDemoNetworkMoveDataContainer()
{
	NewMoveData = &MoveData[0];
	PendingMoveData = &MoveData[1];
	OldMoveData = &MoveData[2];
}

bool FNetDemoNetworkMoveDataContainer::Serialize(UCharacterMovementComponent& CharacterMovement, FArchive& Ar,
	UPackageMap* PackageMap)
{
	if (!FCharacterNetworkMoveDataContainer::Serialize(CharacterMovement, Ar, PackageMap))
	{
		return false;
	}

	// SerializeInt cannot read a number above the limit, so a modified client cannot make the server allocate more.
	uint32 NumRepeatedMoves = RepeatedMoves.Num();
	Ar.SerializeInt(NumRepeatedMoves, MaxRepeatedMoves + 1);
	RepeatedMoves.SetNum(NumRepeatedMoves);
	for (FNetDemoNetworkMoveData& Move : RepeatedMoves)
	{
		if (!Move.Serialize(CharacterMovement, Ar, PackageMap, FCharacterNetworkMoveData::ENetworkMoveType::OldMove))
		{
			return false;
		}
	}
	return !Ar.IsError();
}

void FNetDemoNetworkMoveDataContainer::FillRepeatedMoves(const TArray<FSavedMovePtr>& UnansweredMoves,
	const FSavedMove_Character* NewMove, const FSavedMove_Character* PendingMove)
{
	for (int32 Index = UnansweredMoves.Num() - 1; Index >= 0 && RepeatedMoves.Num() < MaxRepeatedMoves; --Index)
	{
		const FSavedMove_Character* Move = UnansweredMoves[Index].Get();
		if (Move == NewMove || Move == PendingMove)
		{
			continue;
		}

		// The client restarts its movement clock every few minutes; moves from before that would confuse the server.
		if (Move->bOldTimeStampBeforeReset)
		{
			break;
		}

		FNetDemoNetworkMoveData& Repeated = RepeatedMoves.InsertDefaulted_GetRef(0);
		Repeated.ClientFillNetworkMoveData(*Move, FCharacterNetworkMoveData::ENetworkMoveType::OldMove);

		// The server compares positions after the newest move only; a zero here takes almost no room in the packet.
		Repeated.Location = FVector::ZeroVector;
	}
}

FNetDemoNetworkPredictionData_Client::FNetDemoNetworkPredictionData_Client(const UCharacterMovementComponent& ClientMovement)
	: FNetworkPredictionData_Client_Character(ClientMovement)
{
	// Twice the engine's number. When the list is full the engine forgets every unanswered move at once, and 96 moves last only
	// about a second at 100 frames per second: less than an outage that the server still catches up with.
	MaxSavedMoveCount = 192;
}
