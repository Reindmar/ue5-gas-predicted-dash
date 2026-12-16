#include "Character/NetDemoCharacterMovementComponent.h"

#include "AbilitySystem/NetDemoAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Character/NetDemoCorrections.h"
#include "GameFramework/Character.h"
#include "GameFramework/RootMotionSource.h"
#include "HAL/IConsoleManager.h"
#include "NetDemoGameplayTags.h"
#include "OnlineThirdPerson.h"

namespace
{
	/** Moves are repeated until the server has answered the last one of the dash, but no longer than this after its end. */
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
{
	SetNetworkMoveDataContainer(PacketMoves);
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

void UNetDemoCharacterMovementComponent::ResetPredictionData_Client()
{
	Super::ResetPredictionData_Client();

	UnansweredAbilityRequest = FNetDemoMoveAbilityRequest();
	RepeatMovesUntilSeconds = 0.0;
}

void UNetDemoCharacterMovementComponent::ResetPredictionData_Server()
{
	Super::ResetPredictionData_Server();

	LastAcceptedMoveTimeStamp = 0.f;
	LastAcceptedMoveSeconds = GetWorld()->GetTimeSeconds();
}

// ---------------------------------------------------------------------------------------------------------------------
// Speed, sprint and the permission to move
// ---------------------------------------------------------------------------------------------------------------------

void UNetDemoCharacterMovementComponent::SetSprintInput(bool bNewWantsToSprint)
{
	bWantsToSprint = bNewWantsToSprint;
}

void UNetDemoCharacterMovementComponent::UpdateFromCompressedFlags(uint8 Flags)
{
	Super::UpdateFromCompressedFlags(Flags);

	// Called on the server for each received move, and on the client for each move replayed after a correction.
	bWantsToSprint = (Flags & FNetDemoSavedMove::SprintFlag) != 0;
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

bool UNetDemoCharacterMovementComponent::CanAttemptJump() const
{
	// Jumping travels to the server as a move flag, so this check must give the same answer on both sides.
	return Super::CanAttemptJump() && !IsMovementBlocked();
}

void UNetDemoCharacterMovementComponent::PublishSprintTag()
{
	// Horizontal speed only: standing still or jumping on the spot with the key held is not sprinting.
	const bool bSprintingNow = IsSprinting() && Velocity.SizeSquared2D() > UE_KINDA_SMALL_NUMBER;
	if (bSprintingNow == bSprintTagPublished)
	{
		return;
	}
	if (UAbilitySystemComponent* AbilitySystem = GetAbilitySystem())
	{
		AbilitySystem->SetLooseGameplayTagCount(NetDemoTags::State_Sprinting, bSprintingNow ? 1 : 0, EGameplayTagReplicationState::TagOnly);
		bSprintTagPublished = bSprintingNow;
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

// ---------------------------------------------------------------------------------------------------------------------
// Owning client: the request and the moves on their way to the server
// ---------------------------------------------------------------------------------------------------------------------

void UNetDemoCharacterMovementComponent::SendAbilityRequestInMoves(const FNetDemoMoveAbilityRequest& Request)
{
	UnansweredAbilityRequest = Request;

	// The moment the engine also gives to a Root Motion Source that starts now: the end of the last move made.
	UnansweredAbilityRequest.StartTimeStamp = GetPredictionData_Client_Character()->CurrentTimeStamp;
	RepeatMovesUntilSeconds = GetWorld()->GetTimeSeconds() + MaxRepeatMovesTailSeconds;
}

void UNetDemoCharacterMovementComponent::CallServerMovePacked(const FSavedMove_Character* NewMove, const FSavedMove_Character* PendingMove,
	const FSavedMove_Character* OldMove)
{
	// Without the repeats the server would stand in for a lost move by a longer step of the next one. That works while the
	// speed does not change, but where the dash ends, one long step and two short ones finish in different places.
	PacketMoves.RepeatedMoves.Reset();
	if (ShouldRepeatMoves())
	{
		PacketMoves.FillRepeatedMoves(GetPredictionData_Client_Character()->SavedMoves, NewMove, PendingMove);
	}

	// The engine's own repeat of one old move is not needed next to ours, and it would be simulated out of order.
	Super::CallServerMovePacked(NewMove, PendingMove, PacketMoves.RepeatedMoves.IsEmpty() ? OldMove : nullptr);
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

	// An answered move leaves the list, so the last move of the dash is answered when no move with root motion is left.
	const bool bDashUnanswered = GetPredictionData_Client_Character()->SavedMoves.ContainsByPredicate(
		[](const FSavedMovePtr& Move) { return Move->SavedRootMotion.HasActiveRootMotionSources(); });
	if (!bDashUnanswered)
	{
		RepeatMovesUntilSeconds = 0.0;
	}
	return bDashUnanswered;
}

void UNetDemoCharacterMovementComponent::ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse)
{
	Super::ClientHandleMoveResponse(MoveResponse);

	// The server answers a move only after reading it, so it has the request once it answers a move that carried it.
	const FNetworkPredictionData_Client_Character* ClientData = GetPredictionData_Client_Character();
	const FNetDemoSavedMove* AnsweredMove = ClientData ? static_cast<const FNetDemoSavedMove*>(ClientData->LastAckedMove.Get()) : nullptr;
	if (AnsweredMove && AnsweredMove->AbilityRequest.IsValid()
		&& AnsweredMove->AbilityRequest.PredictionKey == UnansweredAbilityRequest.PredictionKey)
	{
		UnansweredAbilityRequest = FNetDemoMoveAbilityRequest();
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Server: the moves that arrive and the abilities they ask for
// ---------------------------------------------------------------------------------------------------------------------

void UNetDemoCharacterMovementComponent::ServerMove_HandleMoveData(const FCharacterNetworkMoveDataContainer& MoveDataContainer)
{
	for (FNetDemoNetworkMoveData& Move : PacketMoves.RepeatedMoves)
	{
		bool bTimeStampReset = false;
		if (IsClientTimeStampValid(Move.TimeStamp, *GetPredictionData_Server_Character(), bTimeStampReset))
		{
			SetCurrentNetworkMoveData(&Move);
			ServerMove_PerformMovement(Move);
		}
	}

	Super::ServerMove_HandleMoveData(MoveDataContainer);
}

void UNetDemoCharacterMovementComponent::ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData)
{
	const FNetDemoNetworkMoveData& Move = static_cast<const FNetDemoNetworkMoveData&>(MoveData);
	const FNetDemoMoveAbilityRequest& Request = Move.AbilityRequest;
	const FNetworkPredictionData_Server_Character& ServerData = *GetPredictionData_Server_Character();

	// A move the engine is about to drop as outdated must not start anything either.
	bool bTimeStampReset = false;
	const bool bMoveAccepted = IsClientTimeStampValid(Move.TimeStamp, ServerData, bTimeStampReset);
	if (bMoveAccepted && Request.IsValid())
	{
		// The step of this move covers all the time since the last move the server has. When the ability started inside it,
		// the part before the start is simulated first, on its own; otherwise lost walking moves would be dashed through.
		// Putting the start into the Root Motion Source instead would not do: a source replaces the velocity of a whole step.
		if (Request.StartTimeStamp > ServerData.CurrentClientTimeStamp && Request.StartTimeStamp < Move.TimeStamp)
		{
			UE_LOG(LogNetDemo, Log, TEXT("Activation: moves were lost before key=%d, %.1f ms are simulated ahead of it"),
				Request.PredictionKey.Current, (Request.StartTimeStamp - ServerData.CurrentClientTimeStamp) * 1000.f);

			// An "old" move is simulated without comparing positions: the client's is known only for the end of the whole step.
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
			// Keeps the source alive: catching up may end the dash and remove it.
			const TSharedPtr<FRootMotionSource> Source = CurrentRootMotion.PendingAddRootMotionSources.Last();
			CatchUpWithClient(*Source, Request.StartTimeStamp, Move.TimeStamp);
		}
	}
	if (bMoveAccepted)
	{
		LastAcceptedMoveTimeStamp = Move.TimeStamp;
		LastAcceptedMoveSeconds = GetWorld()->GetTimeSeconds();
	}

	Super::ServerMove_PerformMovement(MoveData);
}

void UNetDemoCharacterMovementComponent::CatchUpWithClient(FRootMotionSource& Source, float StartTimeStamp, float MoveTimeStamp)
{
	FNetworkPredictionData_Server_Character& ServerData = *GetPredictionData_Server_Character();

	// Every move since the start carries the request, so the start cannot lie before a move that came without it. Without
	// this a modified client could name an earlier start and be given way for free. When the client has restarted its movement
	// clock in between, the difference is negative; that rare case is left to the engine's step.
	const float TimeSinceStart = MoveTimeStamp - FMath::Max(StartTimeStamp, LastAcceptedMoveTimeStamp);
	if (!(TimeSinceStart > 0.f))
	{
		return;
	}

	// What the engine will simulate for this move: at most 0.22 s (1.75 * MaxMoveDeltaTime, CharacterMovementComponent.cpp:12641),
	// less when the server has already moved the silent client's character by itself (ForcePositionUpdate, :8726), and nothing
	// after too long a silence (VerifyClientTimeStamp, :9401).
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
	const float TimeToCatchUp = FMath::Max(0.f, TimeSinceStart - StepLeftToEngine);
	float WayTime = FMath::Min(TimeToCatchUp, ConsoleLimit >= 0.f ? ConsoleLimit : MaxAbilityCatchUpTime);
	if (Source.IsTimeOutEnabled())
	{
		WayTime = FMath::Min(WayTime, Source.GetDuration());
	}

	// Only for as long as the server itself heard nothing. Otherwise a modified client could send a single move from the
	// future and be given the whole dash at once. Packets do not arrive evenly, hence the allowance.
	constexpr float ArrivalJitter = 0.1f;
	const float SecondsOfSilence = static_cast<float>(GetWorld()->GetTimeSeconds() - LastAcceptedMoveSeconds);
	WayTime = FMath::Min(WayTime, SecondsOfSilence + ArrivalJitter);
	UE_LOG(LogNetDemo, Log, TEXT("Activation: the request came %.0f ms after the start, %.0f ms of the way are made up for%s"),
		TimeSinceStart * 1000.f, WayTime * 1000.f, bEndedOnClient ? TEXT(", the client's dash is over") : TEXT(""));

	// A source holds still until its start time has come (RootMotionSource.cpp:1524), so the start is put before this step.
	// Short steps, as the engine makes them itself: the character stops at walls and follows the ground.
	Source.StartTime = ServerData.CurrentClientTimeStamp - WayTime;
	for (float TimeLeft = WayTime; TimeLeft > MIN_TICK_TIME; TimeLeft -= MaxSimulationTimeStep)
	{
		PerformMovement(FMath::Min(TimeLeft, MaxSimulationTimeStep));
	}

	// The clock is the client's, however much of the way was made up for. A dash that is over for the client is over here
	// too, and the engine gets the time since its end for ordinary movement.
	float TimeLeftToEngine = StepLeftToEngine;
	if (bEndedOnClient)
	{
		Source.SetTime(Source.GetDuration());
		NetDemoCorrections::RemoveFinishedRootMotion(*this, StepLeftToEngine);
		TimeLeftToEngine = FMath::Max(TimeSinceStart - Source.GetDuration(), StepLeftToEngine);
	}
	else
	{
		Source.SetTime(TimeToCatchUp);
	}
	ServerData.CurrentClientTimeStamp = FMath::Max(ServerData.CurrentClientTimeStamp, MoveTimeStamp - TimeLeftToEngine);
}

void UNetDemoCharacterMovementComponent::MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags, const FVector& NewAccel)
{
	Super::MoveAutonomous(ClientTimeStamp, DeltaTime, CompressedFlags, NewAccel);

	if (HasValidData() && CharacterOwner->HasAuthority())
	{
		NetDemoCorrections::RemoveFinishedRootMotion(*this, DeltaTime);
	}
}

void UNetDemoCharacterMovementComponent::ServerMoveHandleClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel,
	const FVector& RelativeClientLocation, FMovementBaseInterfaceData* ClientMovementBaseInterfaceData, FName ClientBaseBoneName, uint8 ClientMovementMode)
{
	NetDemoCorrections::AllowNewerAnswerInSameFrame(*GetPredictionData_Server_Character(), GetWorld()->GetTimeSeconds());

	Super::ServerMoveHandleClientError(ClientTimeStamp, DeltaTime, Accel, RelativeClientLocation, ClientMovementBaseInterfaceData, ClientBaseBoneName,
		ClientMovementMode);
}

// ---------------------------------------------------------------------------------------------------------------------
// Owning client: corrections
// ---------------------------------------------------------------------------------------------------------------------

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

// ---------------------------------------------------------------------------------------------------------------------
// Every machine: what the character does, announced to whoever listens
// ---------------------------------------------------------------------------------------------------------------------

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

	if (CharacterOwner->HasAuthority())
	{
		PublishSprintTag();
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
