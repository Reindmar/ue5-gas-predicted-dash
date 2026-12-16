#include "Filming/NetDemoFilmingControls.h"

#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "NetDemoMode.h"
#include "TimerManager.h"

namespace
{
	/** Below the game's own keys, which use priority 0. */
	constexpr int32 MappingPriority = -1;

	constexpr int32 LagMilliseconds = 150;
	constexpr int32 LagVarianceMilliseconds = 10;
	constexpr int32 LossPercent = 10;
	constexpr int32 BurstMilliseconds = 50;
	constexpr float BurstPeriodSeconds = 0.5f;
	constexpr int32 DroppedConnectionMilliseconds = 700;
}

void UNetDemoFilmingControls::BeginPlay()
{
	Super::BeginPlay();

	const AHUD* Hud = Cast<AHUD>(GetOwner());
	APlayerController* PlayerController = Hud ? Hud->GetOwningPlayerController() : nullptr;
	UEnhancedInputLocalPlayerSubsystem* InputSubsystem = PlayerController
		? ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PlayerController->GetLocalPlayer())
		: nullptr;
	if (!InputSubsystem || !InputMapping)
	{
		return;
	}
	InputSubsystem->AddMappingContext(InputMapping, MappingPriority);

	GetOwner()->EnableInput(PlayerController);
	UEnhancedInputComponent* Input = CastChecked<UEnhancedInputComponent>(GetOwner()->InputComponent);
	Input->BindAction(ToggleModeAction, ETriggerEvent::Started, this, &UNetDemoFilmingControls::ToggleMode);
	Input->BindAction(GoodNetworkAction, ETriggerEvent::Started, this, &UNetDemoFilmingControls::UseGoodNetwork);
	Input->BindAction(RandomLossAction, ETriggerEvent::Started, this, &UNetDemoFilmingControls::UseRandomLoss);
	Input->BindAction(LossBurstsAction, ETriggerEvent::Started, this, &UNetDemoFilmingControls::UseLossBursts);
	Input->BindAction(DropConnectionAction, ETriggerEvent::Started, this, &UNetDemoFilmingControls::DropConnection);
}

void UNetDemoFilmingControls::ToggleMode()
{
	IConsoleManager::Get().FindConsoleVariable(TEXT("netdemo.Mode"))->Set(NetDemoMode::IsAfter() ? 0 : 1, ECVF_SetByConsole);
}

void UNetDemoFilmingControls::UseGoodNetwork()
{
	SetNetworkForAllClients(ENetDemoNetworkPreset::Good);
}

void UNetDemoFilmingControls::UseRandomLoss()
{
	SetNetworkForAllClients(ENetDemoNetworkPreset::RandomLoss);
}

void UNetDemoFilmingControls::UseLossBursts()
{
	SetNetworkForAllClients(ENetDemoNetworkPreset::LossBursts);
}

void UNetDemoFilmingControls::DropConnection()
{
	LoseEverything(DroppedConnectionMilliseconds);
}

void UNetDemoFilmingControls::SetNetworkForAllClients(ENetDemoNetworkPreset Preset) const
{
	// Play In Editor runs every client in this process, each in a world of its own. A packaged client finds only itself.
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		const UWorld* World = Context.World();
		const APlayerController* PlayerController = World && World->GetNetMode() == NM_Client ? World->GetFirstPlayerController() : nullptr;
		const AHUD* Hud = PlayerController ? PlayerController->GetHUD() : nullptr;
		if (UNetDemoFilmingControls* Controls = Hud ? Hud->FindComponentByClass<UNetDemoFilmingControls>() : nullptr)
		{
			Controls->SetNetwork(Preset);
		}
	}
}

void UNetDemoFilmingControls::SetNetwork(ENetDemoNetworkPreset Preset)
{
	NetworkPreset = Preset;

#if DO_ENABLE_NET_TEST
	FPacketSimulationSettings Settings;
	if (Preset != ENetDemoNetworkPreset::Good)
	{
		Settings.PktLag = LagMilliseconds;
		Settings.PktLagVariance = LagVarianceMilliseconds;
		Settings.PktIncomingLagMin = LagMilliseconds - LagVarianceMilliseconds;
		Settings.PktIncomingLagMax = LagMilliseconds + LagVarianceMilliseconds;
	}
	if (Preset == ENetDemoNetworkPreset::RandomLoss)
	{
		Settings.PktLoss = LossPercent;
		Settings.PktIncomingLoss = LossPercent;
	}
	GetWorld()->GetNetDriver()->SetPacketSimulationSettings(Settings);
#endif

	FTimerManager& Timers = GetWorld()->GetTimerManager();
	Timers.ClearTimer(BurstTimer);
	if (Preset == ENetDemoNetworkPreset::LossBursts)
	{
		Timers.SetTimer(BurstTimer, FTimerDelegate::CreateUObject(this, &UNetDemoFilmingControls::LoseEverything, BurstMilliseconds),
			BurstPeriodSeconds, true);
	}
}

void UNetDemoFilmingControls::LoseEverything(int32 Milliseconds) const
{
	// The engine offers this only as a console command.
	GEngine->Exec(GetWorld(), *FString::Printf(TEXT("net pktlossburst=%d"), Milliseconds));
}
