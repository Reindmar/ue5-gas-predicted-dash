#include "Character/NetDemoCharacterMovementComponent.h"

#include "AbilitySystem/NetDemoAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GameFramework/Character.h"
#include "GameFramework/RootMotionSource.h"
#include "HAL/IConsoleManager.h"
#include "NetDemoGameplayTags.h"
#include "OnlineThirdPerson.h"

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

	/**
	 * Called before each replayed move. The engine puts back the root motion a move was recorded with, but does nothing for
	 * a move recorded without any: that move would inherit the root motion of the move before it, and PerformMovement drops
	 * finished sources only outside replays. The replay would then go on dashing through every move made after the
	 * dash. Here the dash ends where it ended when the move was recorded.
	 */
	virtual void PrepMoveFor(ACharacter* Character) override
	{
		if (!SavedRootMotion.HasActiveRootMotionSources())
		{
			EndEarlierRootMotion(*Character);
		}
		FSavedMove_Character::PrepMoveFor(Character);
	}

	FNetDemoMoveAbilityRequest AbilityRequest;

private:
	/** Removes the root motion of the move before this one and applies its finish velocity, as the original move did. */
	void EndEarlierRootMotion(ACharacter& Character) const
	{
		UCharacterMovementComponent& Movement = *Character.GetCharacterMovement();
		const FNetworkPredictionData_Client_Character* ClientData = Movement.GetPredictionData_Client_Character();

		// Before the first replayed move the component still holds the root motion of the present, not of that moment.
		// The move the server has just corrected is the one that came before.
		const bool bFirstReplayedMove = ClientData->SavedMoves[0].Get() == this;
		FRootMotionSourceGroup EarlierRootMotion;
		if (!bFirstReplayedMove)
		{
			EarlierRootMotion = Movement.CurrentRootMotion;
		}
		else if (ClientData->LastAckedMove.IsValid())
		{
			EarlierRootMotion = ClientData->LastAckedMove->SavedRootMotion;
		}

		for (const TSharedPtr<FRootMotionSource>& Source : EarlierRootMotion.RootMotionSources)
		{
			Source->Status.SetFlag(ERootMotionSourceStatusFlags::MarkedForRemoval);
		}
		EarlierRootMotion.CleanUpInvalidRootMotion(DeltaTime, Character, Movement);
		Movement.CurrentRootMotion.Clear();
	}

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
			Ar << AbilityRequest.StartTimeStamp;
		}
		return !Ar.IsError();
	}

	FNetDemoMoveAbilityRequest AbilityRequest;
};

/**
 * The moves one packet can hold, each able to hold an ability request: the engine's three (the new one, one the client
 * held back, an old important one) and the repeated ones. The movement component owns one container: the owning client fills it before a packet is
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

	virtual bool Serialize(UCharacterMovementComponent& CharacterMovement, FArchive& Ar, UPackageMap* PackageMap) override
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

	/** About 80 ms of moves at 100 frames per second: longer than the 50 ms bursts of loss the project measures. */
	static constexpr int32 MaxRepeatedMoves = 8;

	/** Moves made right before the others in the packet, oldest first. */
	TArray<FNetDemoNetworkMoveData, TInlineAllocator<MaxRepeatedMoves>> RepeatedMoves;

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

namespace
{
	/** Moves are repeated until the server has answered the last one with root motion, but no longer than this after its end. */
	constexpr double MaxRepeatMovesTailSeconds = 1.0;

	TAutoConsoleVariable<float> CVarMaxAbilityCatchUpTime(
		TEXT("netdemo.MaxAbilityCatchUpTime"),
		-1.f,
		TEXT("Seconds of a late dash's way that the server makes up for at once. Negative: the character's own setting."));
}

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

	// The same moment the engine gives a Root Motion Source applied now as its start: the end of the last move made.
	UnconfirmedAbilityRequest.StartTimeStamp = GetPredictionData_Client_Character()->CurrentTimeStamp;
	RepeatMovesUntilSeconds = GetWorld()->GetTimeSeconds() + MaxRepeatMovesTailSeconds;
}

bool UNetDemoCharacterMovementComponent::ShouldRepeatMoves()
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now >= RepeatMovesUntilSeconds)
	{
		return false;
	}
	if (CurrentRootMotion.HasActiveRootMotionSources())
	{
		RepeatMovesUntilSeconds = Now + MaxRepeatMovesTailSeconds;
		return true;
	}

	// An answered move leaves the list, so the last move with root motion is answered when none is left in it.
	const bool bRootMotionUnanswered = GetPredictionData_Client_Character()->SavedMoves.ContainsByPredicate(
		[](const FSavedMovePtr& Move) { return Move->SavedRootMotion.HasActiveRootMotionSources(); });
	if (!bRootMotionUnanswered)
	{
		RepeatMovesUntilSeconds = 0.0;
	}
	return bRootMotionUnanswered;
}

void UNetDemoCharacterMovementComponent::CallServerMovePacked(const FSavedMove_Character* NewMove, const FSavedMove_Character* PendingMove,
	const FSavedMove_Character* OldMove)
{
	auto& RepeatedMoves = static_cast<FNetDemoNetworkMoveDataContainer&>(*MoveDataContainer).RepeatedMoves;
	RepeatedMoves.Reset();

	if (ShouldRepeatMoves())
	{
		// The server cannot stand in for a lost move by a longer step of the next one. That works while the speed does
		// not change, but where the dash ends one long step and two short ones finish in different places.
		const TArray<FSavedMovePtr>& SavedMoves = GetPredictionData_Client_Character()->SavedMoves;
		for (int32 Index = SavedMoves.Num() - 1; Index >= 0 && RepeatedMoves.Num() < FNetDemoNetworkMoveDataContainer::MaxRepeatedMoves; --Index)
		{
			const FSavedMove_Character* Move = SavedMoves[Index].Get();
			if (Move == NewMove || Move == PendingMove)
			{
				continue;
			}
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

	// The engine's own repeat of one old move is not needed next to ours, and it would be simulated out of order.
	Super::CallServerMovePacked(NewMove, PendingMove, RepeatedMoves.IsEmpty() ? OldMove : nullptr);
}

void UNetDemoCharacterMovementComponent::ServerMove_HandleMoveData(const FCharacterNetworkMoveDataContainer& PacketMoves)
{
	for (FNetDemoNetworkMoveData& Move : static_cast<FNetDemoNetworkMoveDataContainer&>(*MoveDataContainer).RepeatedMoves)
	{
		bool bTimeStampReset = false;
		if (IsClientTimeStampValid(Move.TimeStamp, *GetPredictionData_Server_Character(), bTimeStampReset))
		{
			SetCurrentNetworkMoveData(&Move);
			ServerMove_PerformMovement(Move);
		}
	}

	Super::ServerMove_HandleMoveData(PacketMoves);
}

void UNetDemoCharacterMovementComponent::ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData)
{
	const FNetDemoNetworkMoveData& Move = static_cast<const FNetDemoNetworkMoveData&>(MoveData);
	const FNetDemoMoveAbilityRequest& Request = Move.AbilityRequest;
	const FNetworkPredictionData_Server_Character& ServerData = *GetPredictionData_Server_Character();
	bool bTimeStampReset = false;

	// A move the engine is about to drop as outdated must not start anything either.
	if (Request.IsValid() && IsClientTimeStampValid(Move.TimeStamp, ServerData, bTimeStampReset))
	{
		// The server simulates this move over all the time since the last move it has, which includes the moves lost in
		// between. When the ability started inside that time, the part before the start is simulated first, on its own;
		// otherwise a lost walking move would be dashed through. A client gains nothing by naming a wrong moment: wherever
		// the cut is, the two parts cover the same time the engine would have simulated in one step.
		if (Request.StartTimeStamp > ServerData.CurrentClientTimeStamp && Request.StartTimeStamp < Move.TimeStamp)
		{
			UE_LOG(LogNetDemo, Log, TEXT("Activation: moves were lost before key=%d, %.1f ms are simulated ahead of it"),
				Request.PredictionKey.Current, (Request.StartTimeStamp - ServerData.CurrentClientTimeStamp) * 1000.f);

			// "Old" moves are simulated without comparing the result to the client's position, which is known only for the whole.
			FNetDemoNetworkMoveData MoveBeforeStart = Move;
			MoveBeforeStart.NetworkMoveType = FCharacterNetworkMoveData::ENetworkMoveType::OldMove;
			MoveBeforeStart.TimeStamp = Request.StartTimeStamp;
			Super::ServerMove_PerformMovement(MoveBeforeStart);
		}

		// Handed over before the move is simulated, so the root motion the ability starts already acts in this move. The
		// same request comes with many moves; only the first one starts anything.
		const int32 NumSourcesBefore = CurrentRootMotion.PendingAddRootMotionSources.Num();
		OnAbilityRequestReceived.ExecuteIfBound(Request);
		if (CurrentRootMotion.PendingAddRootMotionSources.Num() > NumSourcesBefore)
		{
			// Held by value: catching up may end the dash and remove the source.
			const TSharedPtr<FRootMotionSource> Source = CurrentRootMotion.PendingAddRootMotionSources.Last();
			CatchUpWithClient(*Source, Request.StartTimeStamp, Move.TimeStamp);
		}
	}

	Super::ServerMove_PerformMovement(MoveData);
}

void UNetDemoCharacterMovementComponent::CatchUpWithClient(FRootMotionSource& Source, float StartTimeStamp, float MoveTimeStamp)
{
	FNetworkPredictionData_Server_Character& ServerData = *GetPredictionData_Server_Character();

	// Every move since the start carries the request, so the start cannot lie before a move that came without it. Without
	// this a modified client could name an earlier start and be given way for free. A start after the move is left over
	// from before a reset of the client's clock; then nothing is late.
	const float TimeSinceStart = MoveTimeStamp - FMath::Max(StartTimeStamp, ServerData.LastReceivedClientTimeStamp);
	if (!(TimeSinceStart > 0.f))
	{
		return;
	}

	// What the engine will simulate for this move: at most 1.75 * MaxMoveDeltaTime = 0.22 s (GetBaseServerMoveDeltaTime,
	// CharacterMovementComponent.cpp:12637), less when the server has already moved the silent client's character by
	// itself (ForcePositionUpdate), and nothing after too long a silence (VerifyClientTimeStamp, :9401).
	const bool bEngineSkipsMove = ServerData.bTriggeringForcedUpdates && ServerData.bForcedUpdateDurationExceeded;
	const float EngineStep = bEngineSkipsMove ? 0.f : ServerData.GetServerMoveDeltaTime(MoveTimeStamp, CharacterOwner->GetActorTimeDilation());
	const bool bEndedOnClient = Source.IsTimeOutEnabled() && TimeSinceStart >= Source.GetDuration();
	if (!bEndedOnClient && EngineStep >= TimeSinceStart - UE_KINDA_SMALL_NUMBER)
	{
		return;
	}

	// The way is covered here. The engine still has to simulate the move itself, or it would not compare positions and answer
	// the client, so it is left a millisecond: 1.5 cm of a dash, which is within its tolerance.
	constexpr float StepLeftToEngine = 0.001f;
	const float ConsoleLimit = CVarMaxAbilityCatchUpTime.GetValueOnGameThread();
	const float CaughtUpTime = FMath::Max(0.f, TimeSinceStart - StepLeftToEngine);
	float WayTime = FMath::Min(CaughtUpTime, ConsoleLimit >= 0.f ? ConsoleLimit : MaxAbilityCatchUpTime);
	if (Source.IsTimeOutEnabled())
	{
		WayTime = FMath::Min(WayTime, Source.GetDuration());
	}
	UE_LOG(LogNetDemo, Log, TEXT("Activation: the request came %.0f ms after the start, %.0f ms of the way are made up for%s"),
		TimeSinceStart * 1000.f, WayTime * 1000.f, bEndedOnClient ? TEXT(", the client's dash is over") : TEXT(""));

	// A source holds still until its start time has come (RootMotionSource.cpp:1557), so the start is put before this step.
	// Short steps, as the engine makes them itself: the character stops at walls and follows the ground.
	Source.StartTime = ServerData.CurrentClientTimeStamp - WayTime;
	for (float TimeLeft = WayTime; TimeLeft > MIN_TICK_TIME; TimeLeft -= MaxSimulationTimeStep)
	{
		PerformMovement(FMath::Min(TimeLeft, MaxSimulationTimeStep));
	}

	// The clock is the client's, however much of the way was made up for. What is over for the client is over here too, and
	// the engine gets the rest of the step for ordinary movement.
	if (bEndedOnClient)
	{
		Source.SetTime(Source.GetDuration());
		RemoveFinishedRootMotion(StepLeftToEngine);
	}
	else
	{
		Source.SetTime(CaughtUpTime);
	}
	const float TimeSinceEnd = bEndedOnClient ? TimeSinceStart - Source.GetDuration() : 0.f;
	ServerData.CurrentClientTimeStamp = FMath::Max(ServerData.CurrentClientTimeStamp, MoveTimeStamp - FMath::Max(TimeSinceEnd, StepLeftToEngine));
}

void UNetDemoCharacterMovementComponent::RemoveFinishedRootMotion(float DeltaTime)
{
	if (!CurrentRootMotion.HasActiveRootMotionSources())
	{
		return;
	}
	CurrentRootMotion.CleanUpInvalidRootMotion(DeltaTime, *CharacterOwner, *this);
	if (!CurrentRootMotion.HasActiveRootMotionSources())
	{
		// Also forgets that a source was setting the velocity; with that flag left on, the character would never brake.
		CurrentRootMotion.Clear();
	}
}

void UNetDemoCharacterMovementComponent::MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags, const FVector& NewAccel)
{
	Super::MoveAutonomous(ClientTimeStamp, DeltaTime, CompressedFlags, NewAccel);

	// The engine removes a finished source, and applies its finish velocity, only when the next move begins. A correction of
	// the dash's last move would be sent in between: as one during root motion, from which the client takes no horizontal
	// velocity. Finishing here makes that correction an ordinary one. For the server's own movement it is the same clamp a
	// moment earlier, as long as the dash's speed limit is not below the jump speed, which it would then cut on the client only.
	if (HasValidData() && CharacterOwner->HasAuthority())
	{
		RemoveFinishedRootMotion(DeltaTime);
	}
}

void UNetDemoCharacterMovementComponent::ServerMoveHandleClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel,
	const FVector& RelativeClientLocation, FMovementBaseInterfaceData* ClientMovementBaseInterfaceData, FName ClientBaseBoneName, uint8 ClientMovementMode)
{
	// A correction carries the position after the corrected move but the root motion of the moment it is sent, at the end of
	// the frame. The engine therefore means a second move in the same frame to replace the first one's correction, but it
	// looks for "the same frame" by comparing this float with the world's time, a double, and the two almost never match.
	// The client then got the position of one move with the dash time of the next. Forgetting the time lets the newer move through.
	FNetworkPredictionData_Server_Character& ServerData = *GetPredictionData_Server_Character();
	if (ServerData.LastUpdateTime == static_cast<float>(GetWorld()->GetTimeSeconds()))
	{
		ServerData.LastUpdateTime = 0.f;
	}

	Super::ServerMoveHandleClientError(ClientTimeStamp, DeltaTime, Accel, RelativeClientLocation, ClientMovementBaseInterfaceData, ClientBaseBoneName,
		ClientMovementMode);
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
		OnPositionCorrected.Broadcast(*this, FVector::Dist(LocationBeforeCorrection, UpdatedComponent->GetComponentLocation()), PendingCorrectionError,
			GetPredictionData_Client_Character()->CurrentTimeStamp - PendingCorrectionTimeStamp);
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
	PendingCorrectionTimeStamp = TimeStamp;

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
