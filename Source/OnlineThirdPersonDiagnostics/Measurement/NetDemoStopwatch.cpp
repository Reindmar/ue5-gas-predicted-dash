#include "Measurement/NetDemoStopwatch.h"

#include "AbilitySystem/NetDemoAbilitySystemComponent.h"
#include "Algo/Count.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Measurement/NetDemoMeasurementRelay.h"
#include "Movement/NetDemoCharacterMovementComponent.h"
#include "OnlineThirdPerson.h"
#include "TimerManager.h"

namespace
{
	/** A mark joins an open record of the same character if it was taken this close to the record's start. */
	constexpr double MatchWindowSeconds = 1.0;

	/** How long the server waits for the clients' reports. Under 300 ms of ping a resent reliable report takes about 0.7 s. */
	constexpr float CollectSeconds = 2.f;

	/** A key press counts as the cause of a movement that begins within this time. */
	constexpr double PressToMovementSeconds = 0.5;

	/** A client's mark further than this from the server's clock is not believed. */
	constexpr double MaxReportAgeSeconds = 3.0;

	/** Honest play opens one record per dash; the cap only stops a client from flooding the server and the other players. */
	constexpr int32 MaxOpenRecordsPerCharacter = 4;

	/** Enough for the last dashes of one player among the dashes and jumps of everybody. */
	constexpr int32 MaxRecentRecords = 16;

	/** Two listeners that hear of one key press read the clock one after the other. */
	constexpr double SamePressSeconds = 0.05;

	/** Right after it spawns a character is dropped onto the floor; that is not a movement anybody started. */
	constexpr float SpawnSettleSeconds = 1.f;

	bool IsPlausibleClientTime(double Seconds)
	{
		return FMath::Abs(FPlatformTime::Seconds() - Seconds) < MaxReportAgeSeconds;
	}
}

void UNetDemoStopwatch::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	AbilityActivatedHandle = UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput.AddUObject(this,
		&UNetDemoStopwatch::HandleAbilityActivatedByInput);
	RootMotionHandle = UNetDemoCharacterMovementComponent::OnRootMotionStarted.AddUObject(this,
		&UNetDemoStopwatch::HandleRootMotionStarted);
	LeftGroundHandle = UNetDemoCharacterMovementComponent::OnLeftGround.AddUObject(this, &UNetDemoStopwatch::HandleLeftGround);
	PostLoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddUObject(this, &UNetDemoStopwatch::HandlePostLogin);
	LogoutHandle = FGameModeEvents::OnGameModeLogoutEvent().AddUObject(this, &UNetDemoStopwatch::HandleLogout);
}

void UNetDemoStopwatch::Deinitialize()
{
	UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput.Remove(AbilityActivatedHandle);
	UNetDemoCharacterMovementComponent::OnRootMotionStarted.Remove(RootMotionHandle);
	UNetDemoCharacterMovementComponent::OnLeftGround.Remove(LeftGroundHandle);
	FGameModeEvents::OnGameModePostLoginEvent().Remove(PostLoginHandle);
	FGameModeEvents::OnGameModeLogoutEvent().Remove(LogoutHandle);

	Super::Deinitialize();
}

bool UNetDemoStopwatch::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UNetDemoStopwatch::SetLocalRelay(ANetDemoMeasurementRelay* Relay)
{
	LocalRelay = Relay;
}

void UNetDemoStopwatch::HandleAbilityActivatedByInput(const UNetDemoAbilitySystemComponent& AbilitySystem,
	const FGameplayTag& InputTag)
{
	// The events are static, and Play In Editor keeps several worlds in one process: take only this world's.
	if (AbilitySystem.GetWorld() == GetWorld())
	{
		LastPressTag = InputTag;
		LastPressSeconds = FPlatformTime::Seconds();
	}
}

void UNetDemoStopwatch::HandleRootMotionStarted(const UNetDemoCharacterMovementComponent& MovementComponent)
{
	MarkMovementStart(MovementComponent, ENetDemoTimedMovement::RootMotion);
}

void UNetDemoStopwatch::HandleLeftGround(const UNetDemoCharacterMovementComponent& MovementComponent)
{
	MarkMovementStart(MovementComponent, ENetDemoTimedMovement::LeftGround);
}

void UNetDemoStopwatch::MarkMovementStart(const UNetDemoCharacterMovementComponent& MovementComponent,
	ENetDemoTimedMovement Movement)
{
	ACharacter* Character = MovementComponent.GetCharacterOwner();
	if (!Character || MovementComponent.GetWorld() != GetWorld() || Character->GetGameTimeSinceCreation() < SpawnSettleSeconds)
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (GetWorld()->GetNetMode() != NM_Client)
	{
		if (FNetDemoStopwatchRecord* Record = FindOrAddOpenRecord(*Character, Movement, Now))
		{
			Record->ServerSeconds = Now;
		}
	}
	else if (ANetDemoMeasurementRelay* Relay = LocalRelay.Get())
	{
		if (Character->IsLocallyControlled())
		{
			// Only a dash is started by an ability input. A movement that no fresh press explains is reported without one.
			const bool bCausedByPress = Movement == ENetDemoTimedMovement::RootMotion
				&& Now - LastPressSeconds < PressToMovementSeconds;
			const FGameplayTag PressTag = bCausedByPress ? LastPressTag : FGameplayTag();
			Relay->ServerReportOwnerMarks(Movement, PressTag, bCausedByPress ? LastPressSeconds : 0.0, Now);
		}
		else
		{
			Relay->ServerReportObserverMark(Character, Movement, Now);
		}
	}
}

void UNetDemoStopwatch::ReceiveOwnerMarks(ACharacter& Character, ENetDemoTimedMovement Movement,
	const FGameplayTag& InputTag, double PressSeconds, double MovementSeconds)
{
	if (!IsPlausibleClientTime(MovementSeconds))
	{
		return;
	}

	// The owner's report may come first: when the activation packet is lost, the server has no mark of its own yet.
	if (FNetDemoStopwatchRecord* Record = FindOrAddOpenRecord(Character, Movement, MovementSeconds))
	{
		const bool bPressFits = PressSeconds <= MovementSeconds && MovementSeconds - PressSeconds < PressToMovementSeconds;
		Record->InputTag = bPressFits ? InputTag : FGameplayTag();
		Record->PressSeconds = bPressFits ? PressSeconds : 0.0;
		Record->OwnerSeconds = MovementSeconds;
	}
}

void UNetDemoStopwatch::ReceiveObserverMark(ACharacter& Character, ENetDemoTimedMovement Movement, double MovementSeconds)
{
	// Another client can see the movement only after the server made it, so an observer's mark never opens a record.
	// With several observers the record keeps the one who saw the movement first.
	FNetDemoStopwatchRecord* Record = IsPlausibleClientTime(MovementSeconds)
		? FindOpenRecord(Character, Movement, MovementSeconds)
		: nullptr;
	if (Record && (Record->ObserverSeconds <= 0.0 || MovementSeconds < Record->ObserverSeconds))
	{
		Record->ObserverSeconds = MovementSeconds;
	}
}

void UNetDemoStopwatch::AddFinishedRecord(const FNetDemoStopwatchRecord& Record)
{
	RecentRecords.Add(Record);
	if (RecentRecords.Num() > MaxRecentRecords)
	{
		RecentRecords.RemoveAt(0);
	}
}

const FNetDemoStopwatchRecord* UNetDemoStopwatch::FindRecord(int32 PlayerId, double PressSeconds) const
{
	return RecentRecords.FindByPredicate([PlayerId, PressSeconds](const FNetDemoStopwatchRecord& Record)
	{
		return Record.PlayerId == PlayerId && FMath::Abs(Record.PressSeconds - PressSeconds) < SamePressSeconds;
	});
}

FNetDemoStopwatchRecord* UNetDemoStopwatch::FindOpenRecord(const ACharacter& Character,
	ENetDemoTimedMovement Movement, double MarkSeconds)
{
	// A mark carries the time it was taken, so a late report still lands in the right record while that record is open.
	for (FOpenRecord& Open : OpenRecords)
	{
		if (Open.Character == &Character && Open.Record.Movement == Movement
			&& FMath::Abs(MarkSeconds - Open.Record.GetStartSeconds()) < MatchWindowSeconds)
		{
			return &Open.Record;
		}
	}
	return nullptr;
}

FNetDemoStopwatchRecord* UNetDemoStopwatch::FindOrAddOpenRecord(ACharacter& Character, ENetDemoTimedMovement Movement,
	double MarkSeconds)
{
	FNetDemoStopwatchRecord* Record = FindOpenRecord(Character, Movement, MarkSeconds);
	return Record ? Record : AddOpenRecord(Character, Movement);
}

FNetDemoStopwatchRecord* UNetDemoStopwatch::AddOpenRecord(ACharacter& Character, ENetDemoTimedMovement Movement)
{
	const int32 OpenForCharacter = Algo::CountIf(OpenRecords,
		[&Character](const FOpenRecord& Open) { return Open.Character == &Character; });
	if (OpenForCharacter >= MaxOpenRecordsPerCharacter)
	{
		return nullptr;
	}

	FOpenRecord& Open = OpenRecords.AddDefaulted_GetRef();
	Open.Id = NextRecordId++;
	Open.Character = &Character;
	Open.Record.Movement = Movement;
	if (const APlayerState* PlayerState = Character.GetPlayerState())
	{
		Open.Record.PlayerId = PlayerState->GetPlayerId();
	}

	FTimerHandle TimerHandle;
	GetWorld()->GetTimerManager().SetTimer(TimerHandle,
		FTimerDelegate::CreateUObject(this, &UNetDemoStopwatch::FinishRecord, Open.Id),
		CollectSeconds, false);
	return &Open.Record;
}

void UNetDemoStopwatch::FinishRecord(int32 RecordId)
{
	const int32 Index = OpenRecords.IndexOfByPredicate([RecordId](const FOpenRecord& Open) { return Open.Id == RecordId; });
	if (Index == INDEX_NONE)
	{
		return;
	}

	const FNetDemoStopwatchRecord Record = OpenRecords[Index].Record;
	OpenRecords.RemoveAt(Index);

	UE_LOG(LogNetDemo, Log, TEXT("Stopwatch: player=%d movement=%s input=%s owner=%s server=%s observer=%s pressed=%.3f"),
		Record.PlayerId,
		*Record.DescribeMovement(),
		*Record.InputTag.ToString(),
		*Record.DescribeMark(Record.OwnerSeconds),
		*Record.DescribeMark(Record.ServerSeconds),
		*Record.DescribeMark(Record.ObserverSeconds),
		Record.PressSeconds);

	for (TActorIterator<ANetDemoMeasurementRelay> It(GetWorld()); It; ++It)
	{
		It->ClientShowRecord(Record);
	}
}

void UNetDemoStopwatch::HandlePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer)
{
	if (GameMode->GetWorld() == GetWorld())
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.Owner = NewPlayer;
		GetWorld()->SpawnActor<ANetDemoMeasurementRelay>(SpawnParameters);
	}
}

void UNetDemoStopwatch::HandleLogout(AGameModeBase* GameMode, AController* Exiting)
{
	if (GameMode->GetWorld() != GetWorld())
	{
		return;
	}

	for (TActorIterator<ANetDemoMeasurementRelay> It(GetWorld()); It; ++It)
	{
		if (It->GetOwner() == Exiting)
		{
			It->Destroy();
		}
	}
}
