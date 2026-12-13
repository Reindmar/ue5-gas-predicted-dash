#include "Measurement/NetDemoStopwatch.h"

#include "AbilitySystem/NetDemoAbilitySystemComponent.h"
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

	constexpr int32 MaxRecentRecords = 3;
}

void UNetDemoStopwatch::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	AbilityActivatedHandle = UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput.AddUObject(this, &UNetDemoStopwatch::HandleAbilityActivatedByInput);
	RootMotionHandle = UNetDemoCharacterMovementComponent::OnRootMotionActiveChanged.AddUObject(this, &UNetDemoStopwatch::HandleRootMotionActiveChanged);
	PostLoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddUObject(this, &UNetDemoStopwatch::HandlePostLogin);
	LogoutHandle = FGameModeEvents::OnGameModeLogoutEvent().AddUObject(this, &UNetDemoStopwatch::HandleLogout);
}

void UNetDemoStopwatch::Deinitialize()
{
	UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput.Remove(AbilityActivatedHandle);
	UNetDemoCharacterMovementComponent::OnRootMotionActiveChanged.Remove(RootMotionHandle);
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

void UNetDemoStopwatch::HandleRootMotionActiveChanged(const UNetDemoCharacterMovementComponent& Movement, bool bActive)
{
	ACharacter* Character = Movement.GetCharacterOwner();
	if (!bActive || !Character || Movement.GetWorld() != GetWorld())
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (GetWorld()->GetNetMode() != NM_Client)
	{
		FindOrAddOpenRecord(*Character, Now).ServerSeconds = Now;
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
	FNetDemoStopwatchRecord& Record = FindOrAddOpenRecord(Character, MovementSeconds);
	Record.InputTag = InputTag;
	Record.PressSeconds = PressSeconds;
	Record.OwnerSeconds = MovementSeconds;
}

void UNetDemoStopwatch::ReceiveObserverMark(ACharacter& Character, double MovementSeconds)
{
	// With several observers the record keeps the one who saw the movement first.
	FNetDemoStopwatchRecord& Record = FindOrAddOpenRecord(Character, MovementSeconds);
	if (Record.ObserverSeconds <= 0.0 || MovementSeconds < Record.ObserverSeconds)
	{
		Record.ObserverSeconds = MovementSeconds;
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

FNetDemoStopwatchRecord& UNetDemoStopwatch::FindOrAddOpenRecord(ACharacter& Character, double MarkSeconds)
{
	// Marks carry the time they were taken, so they find their record however late the report arrives.
	for (FOpenRecord& Open : OpenRecords)
	{
		if (Open.Character == &Character && FMath::Abs(MarkSeconds - Open.Record.GetStartSeconds()) < NetDemoStopwatch::MatchWindowSeconds)
		{
			return Open.Record;
		}
	}

	FOpenRecord& Open = OpenRecords.AddDefaulted_GetRef();
	Open.Id = NextRecordId++;
	Open.Character = &Character;
	Open.Record.Player = Character.GetPlayerState();

	FTimerHandle TimerHandle;
	GetWorld()->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateUObject(this, &UNetDemoStopwatch::FinishRecord, Open.Id),
		NetDemoStopwatch::CollectSeconds, false);
	return Open.Record;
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
		Record.Player ? Record.Player->GetPlayerId() : INDEX_NONE,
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
