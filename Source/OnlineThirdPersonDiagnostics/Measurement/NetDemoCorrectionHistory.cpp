#include "Measurement/NetDemoCorrectionHistory.h"

#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerState.h"
#include "Movement/NetDemoCharacterMovementComponent.h"
#include "OnlineThirdPerson.h"

void UNetDemoCorrectionHistory::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	PositionCorrectedHandle = UNetDemoCharacterMovementComponent::OnPositionCorrected.AddUObject(this,
		&UNetDemoCorrectionHistory::HandlePositionCorrected);
}

void UNetDemoCorrectionHistory::Deinitialize()
{
	UNetDemoCharacterMovementComponent::OnPositionCorrected.Remove(PositionCorrectedHandle);

	Super::Deinitialize();
}

bool UNetDemoCorrectionHistory::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UNetDemoCorrectionHistory::AddTeleport(float MoveTimeStamp)
{
	UnexplainedTeleports.Add(MoveTimeStamp);
	ExplainByTeleports();
}

void UNetDemoCorrectionHistory::HandlePositionCorrected(const UNetDemoCharacterMovementComponent& Movement,
	float JumpDistance, float ErrorDistance, float SecondsSinceMove)
{
	// The event is static, and Play In Editor keeps several worlds in one process: take only this world's.
	if (Movement.GetWorld() != GetWorld())
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	const ACharacter* Character = Movement.GetCharacterOwner();
	const APlayerState* PlayerState = Character ? Character->GetPlayerState() : nullptr;
	const int32 PlayerId = PlayerState ? PlayerState->GetPlayerId() : INDEX_NONE;
	UE_LOG(LogNetDemo, Log, TEXT("Correction: player=%d jump=%.1f cm error=%.1f cm moved=%.3f"),
		PlayerId, JumpDistance, ErrorDistance, Now - SecondsSinceMove);

	if (JumpDistance > VisibleJump)
	{
		FNetDemoCorrection& Correction = Corrections.AddDefaulted_GetRef();
		Correction.ArrivalSeconds = Now;
		Correction.MoveSeconds = Now - SecondsSinceMove;
		Correction.ArrivalTimeStamp = Movement.GetPredictionData_Client_Character()->CurrentTimeStamp;
		Correction.MoveTimeStamp = Correction.ArrivalTimeStamp - SecondsSinceMove;
		Correction.JumpDistance = JumpDistance;
		ExplainByTeleports();
	}
}

void UNetDemoCorrectionHistory::ExplainByTeleports()
{
	for (int32 Index = UnexplainedTeleports.Num() - 1; Index >= 0; --Index)
	{
		// The first move that the server simulated after the teleport brings the correction that moves this client there.
		const float TeleportTimeStamp = UnexplainedTeleports[Index];
		const FNetDemoCorrection* Answer = Corrections.FindByPredicate([TeleportTimeStamp](const FNetDemoCorrection& Correction)
			{ return Correction.MoveTimeStamp > TeleportTimeStamp; });
		if (!Answer)
		{
			continue;
		}

		// Every move the client made before that was still made in the old place, and its correction says the same again.
		const float LearnedTimeStamp = Answer->ArrivalTimeStamp;
		for (FNetDemoCorrection& Correction : Corrections)
		{
			Correction.bCausedByTeleport |= Correction.MoveTimeStamp > TeleportTimeStamp && Correction.MoveTimeStamp <= LearnedTimeStamp;
		}
		UnexplainedTeleports.RemoveAt(Index);
	}
}
