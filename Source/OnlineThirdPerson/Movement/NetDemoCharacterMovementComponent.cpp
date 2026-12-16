#include "Movement/NetDemoCharacterMovementComponent.h"

#include "AbilitySystem/NetDemoAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GameFramework/Character.h"
#include "GameFramework/RootMotionSource.h"
#include "HAL/IConsoleManager.h"
#include "Movement/NetDemoCorrections.h"
#include "NetDemoGameplayTags.h"
#include "OnlineThirdPerson.h"

namespace
{
	/** Moves are repeated until the server has answered the last one of the dash, but no longer than this after its end. */
	constexpr double MaxRepeatSecondsAfterDash = 1.0;

	TAutoConsoleVariable<float> CVarMaxAbilityCatchUpTime(
		TEXT("netdemo.MaxAbilityCatchUpTime"),
		-1.f,
		TEXT("How many seconds of a late dash the server simulates at once. Negative: the character's own setting."));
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
	ForcedWalk.Reset();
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
		AbilitySystem->SetLooseGameplayTagCount(NetDemoTags::State_Sprinting, bSprintingNow ? 1 : 0,
			EGameplayTagReplicationState::TagOnly);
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
	// Moves made before now may still be repeated. They must not ask for a request that this one replaces, or the server would
	// start a dash of seconds ago and refuse the one the player has just made.
	FNetworkPredictionData_Client_Character& ClientData = *GetPredictionData_Client_Character();
	for (const FSavedMovePtr& Move : ClientData.SavedMoves)
	{
		static_cast<FNetDemoSavedMove*>(Move.Get())->AbilityRequest = FNetDemoMoveAbilityRequest();
	}

	UnansweredAbilityRequest = Request;

	// The moment the engine also gives to a Root Motion Source that starts now: the end of the last move made.
	UnansweredAbilityRequest.StartTimeStamp = ClientData.CurrentTimeStamp;
	RepeatMovesUntilSeconds = GetWorld()->GetTimeSeconds() + MaxRepeatSecondsAfterDash;
}

void UNetDemoCharacterMovementComponent::CallServerMovePacked(const FSavedMove_Character* NewMove,
	const FSavedMove_Character* PendingMove, const FSavedMove_Character* OldMove)
{
	// Without the repeats the server would stand in for a lost move by a longer step of the next one. That works while the
	// speed does not change, but where the dash ends, one long step and two short ones finish in different places.
	PacketMoves.RepeatedMoves.Reset();
	if (UpdateMoveRepeating())
	{
		PacketMoves.FillRepeatedMoves(GetPredictionData_Client_Character()->SavedMoves, NewMove, PendingMove);
	}

	// The engine's own repeat of one old move is not needed next to ours: read after them, it would be dropped as outdated.
	Super::CallServerMovePacked(NewMove, PendingMove, PacketMoves.RepeatedMoves.IsEmpty() ? OldMove : nullptr);
}

bool UNetDemoCharacterMovementComponent::UpdateMoveRepeating()
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now >= RepeatMovesUntilSeconds)
	{
		return false;
	}
	if (CurrentRootMotion.HasActiveRootMotionSources())
	{
		RepeatMovesUntilSeconds = Now + MaxRepeatSecondsAfterDash;
		return true;
	}

	// An answered move leaves the list, so the last move of the dash is answered when no move with root motion is left. The
	// engine also empties a list that has grown too long; after such a silence catching up does the work, not the repeats.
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
	const FNetDemoSavedMove* AnsweredMove = ClientData
		? static_cast<const FNetDemoSavedMove*>(ClientData->LastAckedMove.Get())
		: nullptr;
	if (AnsweredMove && AnsweredMove->AbilityRequest.IsValid()
		&& AnsweredMove->AbilityRequest.PredictionKey == UnansweredAbilityRequest.PredictionKey)
	{
		UnansweredAbilityRequest = FNetDemoMoveAbilityRequest();
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Server: the moves that arrive and the abilities they ask for
// ---------------------------------------------------------------------------------------------------------------------

bool UNetDemoCharacterMovementComponent::ForcePositionUpdate(float DeltaTime)
{
	// If anything else has moved the character since, a respawn for example, the way back must not lead across that.
	if (ForcedWalk && ForcedWalk->EndLocation != UpdatedComponent->GetComponentLocation())
	{
		ForcedWalk.Reset();
	}
	if (!ForcedWalk && IsMovingOnGround())
	{
		ForcedWalk.Emplace();
		ForcedWalk->StartTimeStamp = GetPredictionData_Server_Character()->CurrentClientTimeStamp;
		ForcedWalk->StartLocation = UpdatedComponent->GetComponentLocation();
		ForcedWalk->StartVelocity = Velocity;
	}

	const bool bMoved = Super::ForcePositionUpdate(DeltaTime);

	if (ForcedWalk)
	{
		ForcedWalk->EndLocation = UpdatedComponent->GetComponentLocation();
	}
	return bMoved;
}

void UNetDemoCharacterMovementComponent::ServerMove_HandleMoveData(const FCharacterNetworkMoveDataContainer& MoveDataContainer)
{
	// The engine reads every packet into PacketMoves, so the repeated moves are there and not in the argument's own type. Most
	// of them are already simulated; they are skipped here, because the engine would log each one as expired.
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

	// A move the engine is about to drop as outdated must not start anything either.
	bool bTimeStampReset = false;
	if (IsClientTimeStampValid(Move.TimeStamp, *GetPredictionData_Server_Character(), bTimeStampReset))
	{
		if (Move.AbilityRequest.IsValid())
		{
			SimulateTimeBeforeStart(Move);
			StartRequestedAbility(Move);
		}
		LastAcceptedMoveTimeStamp = Move.TimeStamp;
		LastAcceptedMoveSeconds = GetWorld()->GetTimeSeconds();
		ForcedWalk.Reset();
	}

	Super::ServerMove_PerformMovement(MoveData);
}

void UNetDemoCharacterMovementComponent::SimulateTimeBeforeStart(const FNetDemoNetworkMoveData& Move)
{
	// The step of this move covers all the time since the last move the server has. Lost walking moves at its beginning must
	// not be dashed through. Putting the start into the Root Motion Source instead would not do: a source replaces the
	// velocity of a whole step.
	const float StartTimeStamp = Move.AbilityRequest.StartTimeStamp;
	const float ServerTimeStamp = GetPredictionData_Server_Character()->CurrentClientTimeStamp;
	const bool bStartsInsideStep = StartTimeStamp > ServerTimeStamp && StartTimeStamp < Move.TimeStamp;
	if (!bStartsInsideStep)
	{
		return;
	}
	UE_LOG(LogNetDemo, Log, TEXT("Activation: moves were lost before key=%d, %.1f ms are simulated ahead of it"),
		Move.AbilityRequest.PredictionKey.Current, (StartTimeStamp - ServerTimeStamp) * 1000.f);

	// An "old" move is simulated without comparing positions: the client's is known only for the end of the whole step.
	FNetDemoNetworkMoveData MoveBeforeStart = Move;
	MoveBeforeStart.NetworkMoveType = FCharacterNetworkMoveData::ENetworkMoveType::OldMove;
	MoveBeforeStart.TimeStamp = StartTimeStamp;
	Super::ServerMove_PerformMovement(MoveBeforeStart);
}

void UNetDemoCharacterMovementComponent::StartRequestedAbility(const FNetDemoNetworkMoveData& Move)
{
	// The same request comes with many moves; only the first one starts anything. Root motion that the ability starts waits
	// in the list of pending sources until the next simulated move, which is this one.
	const TArray<TSharedPtr<FRootMotionSource>>& PendingSources = CurrentRootMotion.PendingAddRootMotionSources;
	const int32 NumSourcesBefore = PendingSources.Num();
	OnAbilityRequestReceived.ExecuteIfBound(Move.AbilityRequest);
	if (PendingSources.Num() > NumSourcesBefore)
	{
		// Keeps the source alive: catching up may end the dash and remove it.
		const TSharedPtr<FRootMotionSource> Source = PendingSources.Last();
		GoBackToStart(*Source, Move.AbilityRequest.StartTimeStamp);
		CatchUpWithClient(*Source, Move.AbilityRequest.StartTimeStamp, Move.TimeStamp);
	}
}

void UNetDemoCharacterMovementComponent::GoBackToStart(FRootMotionSource& Source, float StartTimeStamp)
{
	FNetworkPredictionData_Server_Character& ServerData = *GetPredictionData_Server_Character();
	const bool bWalkedPastStart = ForcedWalk
		&& StartTimeStamp >= ForcedWalk->StartTimeStamp
		&& StartTimeStamp < ServerData.CurrentClientTimeStamp;
	const bool bNothingElseMovedIt = ForcedWalk
		&& IsMovingOnGround()
		&& ForcedWalk->EndLocation == UpdatedComponent->GetComponentLocation();
	if (!bWalkedPastStart || !bNothingElseMovedIt)
	{
		return;
	}
	UE_LOG(LogNetDemo, Log, TEXT("Activation: the server had walked %.0f ms past the start, going back"),
		(ServerData.CurrentClientTimeStamp - StartTimeStamp) * 1000.f);

	UpdatedComponent->SetWorldLocation(ForcedWalk->StartLocation, false, nullptr, ETeleportType::TeleportPhysics);
	UpdateFloorFromAdjustment();
	Velocity = ForcedWalk->StartVelocity;
	ServerData.CurrentClientTimeStamp = StartTimeStamp;
	Source.StartTime = StartTimeStamp;

	// The dash is put aside for these steps: a source that has not started yet holds the character still.
	const TGuardValue<TArray<TSharedPtr<FRootMotionSource>>> DashPutAside(CurrentRootMotion.PendingAddRootMotionSources, {});
	SimulateInSteps(StartTimeStamp - ForcedWalk->StartTimeStamp);
}

void UNetDemoCharacterMovementComponent::CatchUpWithClient(FRootMotionSource& Source, float StartTimeStamp, float MoveTimeStamp)
{
	// Every move since the start carries the request, so the start cannot lie before a move that came without it. Otherwise a
	// modified client could name an earlier start. Not positive if the client has just restarted its clock.
	const float TimeSinceStart = MoveTimeStamp - FMath::Max(StartTimeStamp, LastAcceptedMoveTimeStamp);
	if (TimeSinceStart <= 0.f)
	{
		return;
	}

	// A short delay fits into the engine's own step. Not if the dash has also ended in that time: what follows its end is
	// ordinary movement, and a source replaces the velocity of a whole step.
	const bool bEndedOnClient = Source.IsTimeOutEnabled() && TimeSinceStart >= Source.GetDuration();
	const bool bEngineStepIsEnough = GetEngineStep(MoveTimeStamp) >= TimeSinceStart - UE_KINDA_SMALL_NUMBER;
	if (bEngineStepIsEnough && !bEndedOnClient)
	{
		return;
	}

	// The engine must still simulate the move itself, or it would not compare positions and answer the client. One
	// millisecond is left for it: 1.5 cm of a dash, within its tolerance.
	constexpr float MinEngineTime = 0.001f;
	const float MissedTime = FMath::Max(0.f, TimeSinceStart - MinEngineTime);
	const float CatchUpTime = FMath::Min(MissedTime, GetCatchUpLimit(Source, StartTimeStamp));
	UE_LOG(LogNetDemo, Log, TEXT("Activation: the request came %.0f ms after the start, catching up %.0f ms%s"),
		TimeSinceStart * 1000.f, CatchUpTime * 1000.f, bEndedOnClient ? TEXT(", the client's dash is over") : TEXT(""));

	// A source holds still until its start time has come (FRootMotionSourceGroup::PrepareRootMotion), so the start is put
	// before this step.
	FNetworkPredictionData_Server_Character& ServerData = *GetPredictionData_Server_Character();
	Source.StartTime = ServerData.CurrentClientTimeStamp - CatchUpTime;
	SimulateInSteps(CatchUpTime);

	// The dash's clock is the client's, however much was caught up. A dash that is over for the client is over here too, and
	// the engine gets the time since its end for ordinary movement.
	float EngineTime = MinEngineTime;
	if (bEndedOnClient)
	{
		Source.SetTime(Source.GetDuration());
		NetDemoCorrections::RemoveFinishedRootMotion(*this, MinEngineTime);
		EngineTime = FMath::Max(TimeSinceStart - Source.GetDuration(), MinEngineTime);
	}
	else
	{
		Source.SetTime(MissedTime);
	}
	ServerData.CurrentClientTimeStamp = FMath::Max(ServerData.CurrentClientTimeStamp, MoveTimeStamp - EngineTime);
}

void UNetDemoCharacterMovementComponent::SimulateInSteps(float Seconds)
{
	for (float TimeLeft = Seconds; TimeLeft > MIN_TICK_TIME; TimeLeft -= MaxSimulationTimeStep)
	{
		PerformMovement(FMath::Min(TimeLeft, MaxSimulationTimeStep));
	}
}

float UNetDemoCharacterMovementComponent::GetEngineStep(float MoveTimeStamp) const
{
	// Less than 0.22 s if the server has already moved the silent client's character by itself (ForcePositionUpdate), and
	// nothing after too long a silence (VerifyClientTimeStamp).
	const FNetworkPredictionData_Server_Character& ServerData = *GetPredictionData_Server_Character();
	const bool bEngineSkipsMove = ServerData.bTriggeringForcedUpdates && ServerData.bForcedUpdateDurationExceeded;
	return bEngineSkipsMove ? 0.f : ServerData.GetServerMoveDeltaTime(MoveTimeStamp, CharacterOwner->GetActorTimeDilation());
}

float UNetDemoCharacterMovementComponent::GetCatchUpLimit(const FRootMotionSource& Source, float StartTimeStamp) const
{
	const float ConsoleLimit = CVarMaxAbilityCatchUpTime.GetValueOnGameThread();
	float Limit = ConsoleLimit >= 0.f ? ConsoleLimit : MaxAbilityCatchUpTime;
	if (Source.IsTimeOutEnabled())
	{
		Limit = FMath::Min(Limit, Source.GetDuration());
	}

	// No more than the silence the server itself has heard. Otherwise a modified client could send a single move from the
	// future and be given the whole dash at once. The part of the silence before the start has gone into walking. Packets do
	// not arrive evenly, hence the allowance.
	constexpr float ArrivalJitter = 0.1f;
	const float SecondsOfSilence = static_cast<float>(GetWorld()->GetTimeSeconds() - LastAcceptedMoveSeconds);
	const float SecondsBeforeStart = FMath::Max(0.f, StartTimeStamp - LastAcceptedMoveTimeStamp);
	return FMath::Clamp(SecondsOfSilence - SecondsBeforeStart + ArrivalJitter, 0.f, Limit);
}

void UNetDemoCharacterMovementComponent::MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags,
	const FVector& NewAccel)
{
	Super::MoveAutonomous(ClientTimeStamp, DeltaTime, CompressedFlags, NewAccel);

	if (HasValidData() && CharacterOwner->HasAuthority())
	{
		NetDemoCorrections::RemoveFinishedRootMotion(*this, DeltaTime);
	}
}

void UNetDemoCharacterMovementComponent::ServerMoveHandleClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel,
	const FVector& RelativeClientLocation, FMovementBaseInterfaceData* ClientMovementBaseInterfaceData,
	FName ClientBaseBoneName, uint8 ClientMovementMode)
{
	NetDemoCorrections::AllowNewerAnswerInSameFrame(*GetPredictionData_Server_Character(), GetWorld()->GetTimeSeconds());

	Super::ServerMoveHandleClientError(ClientTimeStamp, DeltaTime, Accel, RelativeClientLocation,
		ClientMovementBaseInterfaceData, ClientBaseBoneName, ClientMovementMode);
}

// ---------------------------------------------------------------------------------------------------------------------
// Owning client: corrections
// ---------------------------------------------------------------------------------------------------------------------

void UNetDemoCharacterMovementComponent::OnClientCorrectionReceived(FNetworkPredictionData_Client_Character& ClientData,
	float TimeStamp, FVector NewLocation, FVector NewVelocity, FMovementBaseInterfaceData* NewMovementBaseInterfaceData,
	FName NewBaseBoneName, bool bHasBase, bool bBaseRelativePosition, uint8 ServerMovementMode, FVector ServerGravityDirection)
{
	// The engine calls this before it moves the character to the server's position. The place it stood in is kept
	// until the replay (ClientUpdatePositionAfterServerUpdate) shows where the correction really leaves it.
	if (!PendingCorrection.IsSet())
	{
		PendingCorrection.Emplace().LocationBefore = UpdatedComponent->GetComponentLocation();
	}

	// The engine has just made the corrected move the last acknowledged one; it still remembers where the client ended it.
	const FSavedMove_Character* CorrectedMove = ClientData.LastAckedMove.Get();
	PendingCorrection->Error = CorrectedMove ? FVector::Dist(CorrectedMove->SavedLocation, NewLocation) : 0.f;
	PendingCorrection->MoveTimeStamp = TimeStamp;

	Super::OnClientCorrectionReceived(ClientData, TimeStamp, NewLocation, NewVelocity, NewMovementBaseInterfaceData,
		NewBaseBoneName, bHasBase, bBaseRelativePosition, ServerMovementMode, ServerGravityDirection);
}

bool UNetDemoCharacterMovementComponent::ClientUpdatePositionAfterServerUpdate()
{
	// Replaying saved moves overwrites the flag with what each old move held. Put the player's current request back
	// afterwards, the same way the engine restores bWantsToCrouch.
	const bool bRealWantsToSprint = bWantsToSprint;
	const bool bResult = Super::ClientUpdatePositionAfterServerUpdate();
	bWantsToSprint = bRealWantsToSprint;

	if (PendingCorrection.IsSet())
	{
		const float JumpDistance = FVector::Dist(PendingCorrection->LocationBefore, UpdatedComponent->GetComponentLocation());
		const float SecondsSinceMove = GetPredictionData_Client_Character()->CurrentTimeStamp - PendingCorrection->MoveTimeStamp;
		OnPositionCorrected.Broadcast(*this, JumpDistance, PendingCorrection->Error, SecondsSinceMove);
		PendingCorrection.Reset();
	}
	return bResult;
}

// ---------------------------------------------------------------------------------------------------------------------
// Every machine: what the character does, announced to whoever listens
// ---------------------------------------------------------------------------------------------------------------------

void UNetDemoCharacterMovementComponent::OnMovementUpdated(float DeltaSeconds, const FVector& OldLocation,
	const FVector& OldVelocity)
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
