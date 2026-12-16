#include "Measurement/NetDemoMeasurementRelay.h"

#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Measurement/NetDemoCorrectionHistory.h"
#include "Measurement/NetDemoStopwatch.h"

ANetDemoMeasurementRelay::ANetDemoMeasurementRelay()
{
	bReplicates = true;

	// One client's private line to the server: nobody else needs a copy.
	bOnlyRelevantToOwner = true;
}

void ANetDemoMeasurementRelay::BeginPlay()
{
	Super::BeginPlay();

	// A client only ever receives its own relay, so the one that arrives is the line to use.
	if (GetNetMode() == NM_Client)
	{
		GetWorld()->GetSubsystem<UNetDemoStopwatch>()->SetLocalRelay(this);
	}
}

void ANetDemoMeasurementRelay::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GetNetMode() == NM_Client)
	{
		if (UNetDemoStopwatch* Stopwatch = GetWorld()->GetSubsystem<UNetDemoStopwatch>())
		{
			Stopwatch->SetLocalRelay(nullptr);
		}
	}

	Super::EndPlay(EndPlayReason);
}

void ANetDemoMeasurementRelay::ServerReportOwnerMarks_Implementation(ENetDemoTimedMovement Movement,
	FGameplayTag InputTag, double PressSeconds, double MovementSeconds)
{
	// The network carries more values than the enum has, and a modified client can send one of them.
	if (Movement > ENetDemoTimedMovement::LeftGround)
	{
		return;
	}

	// A client reports only about its own character, so the server takes the character from the sender, not from the message.
	const APlayerController* Sender = Cast<APlayerController>(GetOwner());
	if (ACharacter* Character = Sender ? Sender->GetCharacter() : nullptr)
	{
		GetWorld()->GetSubsystem<UNetDemoStopwatch>()->ReceiveOwnerMarks(*Character, Movement, InputTag, PressSeconds,
			MovementSeconds);
	}
}

void ANetDemoMeasurementRelay::ServerReportObserverMark_Implementation(ACharacter* Character,
	ENetDemoTimedMovement Movement, double MovementSeconds)
{
	// A client observes other players' characters only; about its own it reports through ServerReportOwnerMarks.
	const APlayerController* Sender = Cast<APlayerController>(GetOwner());
	if (Character && Sender && Character != Sender->GetCharacter())
	{
		GetWorld()->GetSubsystem<UNetDemoStopwatch>()->ReceiveObserverMark(*Character, Movement, MovementSeconds);
	}
}

void ANetDemoMeasurementRelay::ClientShowRecord_Implementation(const FNetDemoStopwatchRecord& Record)
{
	GetWorld()->GetSubsystem<UNetDemoStopwatch>()->AddFinishedRecord(Record);
}

void ANetDemoMeasurementRelay::ClientReportTeleport_Implementation(float MoveTimeStamp)
{
	GetWorld()->GetSubsystem<UNetDemoCorrectionHistory>()->AddTeleport(MoveTimeStamp);
}
