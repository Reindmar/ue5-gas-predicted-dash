#include "Measurement/NetDemoTeleportWatch.h"

#include "Components/SceneComponent.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameNetworkManager.h"
#include "GameFramework/PlayerController.h"
#include "Measurement/NetDemoMeasurementRelay.h"
#include "TimerManager.h"

void UNetDemoTeleportWatch::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Only a server has a game mode, so only there this is ever called.
	PostLoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddUObject(this, &UNetDemoTeleportWatch::HandlePostLogin);
}

void UNetDemoTeleportWatch::Deinitialize()
{
	FGameModeEvents::OnGameModePostLoginEvent().Remove(PostLoginHandle);

	Super::Deinitialize();
}

bool UNetDemoTeleportWatch::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UNetDemoTeleportWatch::HandlePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer)
{
	if (GameMode->GetWorld() == GetWorld())
	{
		NewPlayer->OnPossessedPawnChanged.AddUniqueDynamic(this, &UNetDemoTeleportWatch::HandlePossessedPawnChanged);
		HandlePossessedPawnChanged(nullptr, NewPlayer->GetPawn());
	}
}

void UNetDemoTeleportWatch::HandlePossessedPawnChanged(APawn* OldPawn, APawn* NewPawn)
{
	if (USceneComponent* OldRoot = OldPawn ? OldPawn->GetRootComponent() : nullptr)
	{
		OldRoot->TransformUpdated.RemoveAll(this);
	}
	if (USceneComponent* NewRoot = NewPawn ? NewPawn->GetRootComponent() : nullptr)
	{
		NewRoot->TransformUpdated.AddUObject(this, &UNetDemoTeleportWatch::HandleTransformUpdated);
	}
}

void UNetDemoTeleportWatch::HandleTransformUpdated(USceneComponent* Root, EUpdateTransformFlags Flags, ETeleportType Teleport)
{
	const ACharacter* Character = Cast<ACharacter>(Root->GetOwner());
	const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	if (Teleport == ETeleportType::None || !Movement)
	{
		return;
	}

	// Movement also places a character without a sweep: where its own step ends, and where it goes back to before it catches up
	// with a dash, which is then pending. Those are no teleports, and their mistakes must show.
	// The engine corrects nobody for less than its tolerance, so no correction would follow a smaller one.
	const bool bFarFromLastStep = FVector::DistSquared(Root->GetComponentLocation(), Movement->GetLastUpdateLocation())
		> GetDefault<AGameNetworkManager>()->MAXPOSITIONERRORSQUARED;
	const bool bGoingBackForDash = !Movement->CurrentRootMotion.PendingAddRootMotionSources.IsEmpty();
	if (!bFarFromLastStep || bGoingBackForDash)
	{
		return;
	}

	// Sent from the next tick: the automatic tests teleport from an editor script, and while one runs the engine executes every
	// RPC on the spot instead of sending it (AActor::GetFunctionCallspace).
	const float MoveTimeStamp = Movement->GetPredictionData_Server_Character()->CurrentClientTimeStamp;
	for (TActorIterator<ANetDemoMeasurementRelay> It(GetWorld()); It; ++It)
	{
		if (It->GetOwner() == Character->GetController())
		{
			GetWorld()->GetTimerManager().SetTimerForNextTick(
				FTimerDelegate::CreateUObject(*It, &ANetDemoMeasurementRelay::ClientReportTeleport, MoveTimeStamp));
		}
	}
}
