#include "Measurement/NetDemoStopwatch.h"

#include "AbilitySystem/NetDemoAbilitySystemComponent.h"
#include "Algo/Count.h"
#include "Character/NetDemoCharacterMovementComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Measurement/NetDemoMeasurementRelay.h"
#include "OnlineThirdPerson.h"
#include "TimerManager.h"

namespace NetDemoStopwatch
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

	constexpr int32 MaxRecentRecords = 3;

	bool IsPlausibleClientTime(double Seconds)
	{
		return FMath::Abs(FPlatformTime::Seconds() - Seconds) < MaxReportAgeSeconds;
	}
}

void UNetDemoStopwatch::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	AbilityActivatedHandle = UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput.AddUObject(this, &UNetDemoStopwatch::HandleAbilityActivatedByInput);
	RootMotionHandle = UNetDemoCharacterMovementComponent::OnRootMotionStarted.AddUObject(this, &UNetDemoStopwatch::HandleRootMotionStarted);
	PostLoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddUObject(this, &UNetDemoStopwatch::HandlePostLogin);
	LogoutHandle = FGameModeEvents::OnGameModeLogoutEvent().AddUObject(this, &UNetDemoStopwatch::HandleLogout);
}

void UNetDemoStopwatch::Deinitialize()
{
	UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput.Remove(AbilityActivatedHandle);
	UNetDemoCharacterMovementComponent::OnRootMotionStarted.Remove(RootMotionHandle);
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

void UNetDemoStopwatch::HandleAbilityActivatedByInput(const UNetDemoAbilitySystemComponent& AbilitySystem, const FGameplayTag& InputTag)
{
	// The events are static, and Play In Editor keeps several worlds in one process: take only this world's.
	if (AbilitySystem.GetWorld() == GetWorld())
	{
		LastPressTag = InputTag;
		LastPressSeconds = FPlatformTime::Seconds();
	}
}

void UNetDemoStopwatch::HandleRootMotionStarted(const UNetDemoCharacterMovementComponent& Movement)
{
	ACharacter* Character = Movement.GetCharacterOwner();
	if (!Character || Movement.GetWorld() != GetWorld())
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (GetWorld()->GetNetMode() != NM_Client)
	{
		FNetDemoStopwatchRecord* Record = FindOpenRecord(*Character, Now);
		if (!Record)
		{
			Record = AddOpenRecord(*Character);
		}
		if (Record)
		{
			Record->ServerSeconds = Now;
		}
	}
	else if (ANetDemoMeasurementRelay* Relay = LocalRelay.Get())
	{
		if (Character->IsLocallyControlled())
		{
			// A movement that no fresh key press explains is reported without one.
			const bool bCausedByPress = Now - LastPressSeconds < NetDemoStopwatch::PressToMovementSeconds;
			Relay->ServerReportOwnerMarks(bCausedByPress ? LastPressTag : FGameplayTag(), bCausedByPress ? LastPressSeconds : 0.0, Now);
		}
		else
		{
			Relay->ServerReportObserverMark(Character, Now);
		}
	}
}

void UNetDemoStopwatch::ReceiveOwnerMarks(ACharacter& Character, const FGameplayTag& InputTag, double PressSeconds, double MovementSeconds)
{
	if (!NetDemoStopwatch::IsPlausibleClientTime(MovementSeconds))
	{
		return;
	}

	// The owner's report may come first: when the activation packet is lost, the server has no mark of its own yet.
	FNetDemoStopwatchRecord* Record = FindOpenRecord(Character, MovementSeconds);
	if (!Record)
	{
		Record = AddOpenRecord(Character);
	}
	if (Record)
	{
		const bool bPressFits = PressSeconds <= MovementSeconds && MovementSeconds - PressSeconds < NetDemoStopwatch::PressToMovementSeconds;
		Record->InputTag = bPressFits ? InputTag : FGameplayTag();
		Record->PressSeconds = bPressFits ? PressSeconds : 0.0;
		Record->OwnerSeconds = MovementSeconds;
	}
}

void UNetDemoStopwatch::ReceiveObserverMark(ACharacter& Character, double MovementSeconds)
{
	// Another client can see the movement only after the server made it, so an observer's mark never opens a record.
	// With several observers the record keeps the one who saw the movement first.
	FNetDemoStopwatchRecord* Record = NetDemoStopwatch::IsPlausibleClientTime(MovementSeconds) ? FindOpenRecord(Character, MovementSeconds) : nullptr;
	if (Record && (Record->ObserverSeconds <= 0.0 || MovementSeconds < Record->ObserverSeconds))
	{
		Record->ObserverSeconds = MovementSeconds;
	}
}

void UNetDemoStopwatch::AddFinishedRecord(const FNetDemoStopwatchRecord& Record)
{
	RecentRecords.Add(Record);
	if (RecentRecords.Num() > NetDemoStopwatch::MaxRecentRecords)
	{
		RecentRecords.RemoveAt(0);
	}
}

FNetDemoStopwatchRecord* UNetDemoStopwatch::FindOpenRecord(const ACharacter& Character, double MarkSeconds)
{
	// A mark carries the time it was taken, so a late report still lands in the right record while that record is open.
	for (FOpenRecord& Open : OpenRecords)
	{
		if (Open.Character == &Character && FMath::Abs(MarkSeconds - Open.Record.GetStartSeconds()) < NetDemoStopwatch::MatchWindowSeconds)
		{
			return &Open.Record;
		}
	}
	return nullptr;
}

FNetDemoStopwatchRecord* UNetDemoStopwatch::AddOpenRecord(ACharacter& Character)
{
	const int32 OpenForCharacter = Algo::CountIf(OpenRecords, [&Character](const FOpenRecord& Open) { return Open.Character == &Character; });
	if (OpenForCharacter >= NetDemoStopwatch::MaxOpenRecordsPerCharacter)
	{
		return nullptr;
	}

	FOpenRecord& Open = OpenRecords.AddDefaulted_GetRef();
	Open.Id = NextRecordId++;
	Open.Character = &Character;
	if (const APlayerState* PlayerState = Character.GetPlayerState())
	{
		Open.Record.PlayerId = PlayerState->GetPlayerId();
	}

	FTimerHandle TimerHandle;
	GetWorld()->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateUObject(this, &UNetDemoStopwatch::FinishRecord, Open.Id),
		NetDemoStopwatch::CollectSeconds, false);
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

	UE_LOG(LogNetDemo, Log, TEXT("Stopwatch: player=%d input=%s owner=%s server=%s observer=%s"),
		Record.PlayerId,
		*Record.InputTag.ToString(),
		*Record.DescribeMark(Record.OwnerSeconds),
		*Record.DescribeMark(Record.ServerSeconds),
		*Record.DescribeMark(Record.ObserverSeconds));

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
