#include "Measurement/NetDemoCorrectionCounter.h"

#include "Algo/Count.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerState.h"
#include "Movement/NetDemoCharacterMovementComponent.h"
#include "OnlineThirdPerson.h"

void UNetDemoCorrectionCounter::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	PositionCorrectedHandle = UNetDemoCharacterMovementComponent::OnPositionCorrected.AddUObject(this,
		&UNetDemoCorrectionCounter::HandlePositionCorrected);
}

void UNetDemoCorrectionCounter::Deinitialize()
{
	UNetDemoCharacterMovementComponent::OnPositionCorrected.Remove(PositionCorrectedHandle);

	Super::Deinitialize();
}

bool UNetDemoCorrectionCounter::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

int32 UNetDemoCorrectionCounter::GetRecentCount() const
{
	const double WindowStart = FPlatformTime::Seconds() - WindowSeconds;
	return Algo::CountIf(Corrections, [WindowStart](const FCorrection& Correction) { return Correction.Seconds >= WindowStart; });
}

float UNetDemoCorrectionCounter::GetRecentLargestJump() const
{
	const double WindowStart = FPlatformTime::Seconds() - WindowSeconds;
	float LargestJump = 0.f;
	for (const FCorrection& Correction : Corrections)
	{
		if (Correction.Seconds >= WindowStart)
		{
			LargestJump = FMath::Max(LargestJump, Correction.JumpDistance);
		}
	}
	return LargestJump;
}

void UNetDemoCorrectionCounter::HandlePositionCorrected(const UNetDemoCharacterMovementComponent& Movement,
	float JumpDistance, float ErrorDistance, float SecondsSinceMove)
{
	// The event is static, and Play In Editor keeps several worlds in one process: take only this world's.
	if (Movement.GetWorld() != GetWorld())
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	Corrections.RemoveAll([Now](const FCorrection& Correction) { return Correction.Seconds < Now - WindowSeconds; });
	Corrections.Add({ Now, JumpDistance });

	const ACharacter* Character = Movement.GetCharacterOwner();
	const APlayerState* PlayerState = Character ? Character->GetPlayerState() : nullptr;
	const int32 PlayerId = PlayerState ? PlayerState->GetPlayerId() : INDEX_NONE;
	UE_LOG(LogNetDemo, Log, TEXT("Correction: player=%d jump=%.1f cm error=%.1f cm moved=%.3f"),
		PlayerId, JumpDistance, ErrorDistance, Now - SecondsSinceMove);
}
