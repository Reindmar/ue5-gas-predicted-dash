#include "UI/NetDemoHUD.h"

#include "AbilitySystemComponent.h"
#include "Character/NetDemoCharacter.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "Filming/NetDemoFilmingControls.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Measurement/NetDemoCorrectionHistory.h"
#include "Measurement/NetDemoDashHistory.h"
#include "NetDemoMode.h"
#include "UI/NetDemoDashTimeline.h"
#include "UI/NetDemoHudCanvas.h"
#include "UI/NetDemoStatePanel.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	TAutoConsoleVariable<bool> CVarHudForVideo(
		TEXT("netdemo.HudForVideo"),
		false,
		TEXT("Shows only the story of the dash, in larger text, for a video that is made smaller afterwards."));

	constexpr float VideoTextScale = 1.6f;

	/** Font sizes in points on a 1080-line screen. */
	constexpr float HugeFont = 34.f;
	constexpr float TallyFont = 24.f;
	constexpr float LargeFont = 20.f;
	constexpr float MediumFont = 14.f;
	constexpr float SmallFont = 11.f;

	/** The distance of everything from the edges of the screen. */
	constexpr float Margin = 20.f;

	/** The room under the tally for the line about the keys. */
	constexpr float HintHeight = 36.f;
}

ANetDemoHUD::ANetDemoHUD()
{
	static const ConstructorHelpers::FObjectFinder<UFont> Roboto(TEXT("/Engine/EngineFonts/Roboto"));
	Typeface = Roboto.Object;

	FilmingControls = CreateDefaultSubobject<UNetDemoFilmingControls>(TEXT("FilmingControls"));
}

void ANetDemoHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!Canvas || !Typeface)
	{
		return;
	}

	// First what belongs to the world, so the panels are never covered by it.
	const bool bForVideo = CVarHudForVideo.GetValueOnGameThread();
	FNetDemoHudCanvas HudCanvas(*Canvas, *Typeface, bForVideo ? VideoTextScale : 1.f);
	if (!bForVideo)
	{
		DrawOtherCharacters(HudCanvas);
		DrawCrosshair();
	}

	DrawHeader(HudCanvas);
	DrawCorrections(HudCanvas);
	DrawConnectionLost(HudCanvas);
	DrawTally(HudCanvas);
	if (!bForVideo)
	{
		DrawKeys(HudCanvas);
		DrawTimeline(HudCanvas);
		DrawOwnCharacter(HudCanvas);
	}
}

void ANetDemoHUD::DrawHeader(FNetDemoHudCanvas& HudCanvas) const
{
	const bool bAfter = NetDemoMode::IsAfter();
	const FNetDemoHudSpan Mode = bAfter
		? FNetDemoHudSpan{ TEXT("AFTER"), NetDemoHudColors::Good }
		: FNetDemoHudSpan{ TEXT("BEFORE"), NetDemoHudColors::Bad };
	const FNetDemoHudSpan Explanation{ bAfter
		? TEXT("The dash request rides inside the movement packets")
		: TEXT("Stock GAS: the dash request travels separately from movement") };
	HudCanvas.DrawCaption({
			{ { Mode }, HudCanvas.MakeFont(HugeFont, true) },
			{ { Explanation }, HudCanvas.MakeFont(MediumFont) },
			{ { { DescribeNetwork(), NetDemoHudColors::Dim } }, HudCanvas.MakeFont(MediumFont) } },
		{ FVector2D(HudCanvas.GetWidth() * 0.5, HudCanvas.Scaled(Margin)), FVector2D(0.5, 0.0) });
}

FString ANetDemoHUD::DescribeNetwork() const
{
	const APlayerController* PlayerController = GetOwningPlayerController();
	const APlayerState* PlayerState = PlayerController ? PlayerController->PlayerState : nullptr;
	const UNetConnection* Connection = PlayerController ? PlayerController->GetNetConnection() : nullptr;
	if (!PlayerState || !Connection)
	{
		return TEXT("Network: no connection");
	}

	// The measured share swings by several percent, so the emulated one is shown when there is one.
	float LossPercent = Connection->GetInLossPercentage().GetAvgLossPercentage() * 100.f;
#if DO_ENABLE_NET_TEST
	if (Connection->PacketSimulationSettings.PktIncomingLoss > 0)
	{
		LossPercent = Connection->PacketSimulationSettings.PktIncomingLoss;
	}
#endif
	const float RoundTrip = FMath::GridSnap(PlayerState->GetPingInMilliseconds(), 10.f);
	const FString Loss = FilmingControls->GetNetworkPreset() == ENetDemoNetworkPreset::LossBursts
		? FString(TEXT("all packets lost for a moment, twice a second"))
		: FString::Printf(TEXT("%.0f%% packets lost"), LossPercent);
	return FString::Printf(TEXT("Network: \u2248%.0f ms round trip \u00B7 %s"), RoundTrip, *Loss);
}

void ANetDemoHUD::DrawCorrections(FNetDemoHudCanvas& HudCanvas) const
{
	constexpr double ShownSeconds = 1.5;
	constexpr int32 MaxShown = 6;

	const double Now = FPlatformTime::Seconds();
	const FSlateFontInfo Font = HudCanvas.MakeFont(LargeFont, true);
	// Below the horizon, where no name of a distant player can get in the way.
	FVector2D Position(HudCanvas.Scaled(Margin), HudCanvas.GetHeight() * 0.52);
	int32 NumShown = 0;

	const TArray<FNetDemoCorrection>& Corrections = GetWorld()->GetSubsystem<UNetDemoCorrectionHistory>()->GetCorrections();
	for (int32 Index = Corrections.Num() - 1; Index >= 0 && NumShown < MaxShown; --Index)
	{
		const double SecondsLeft = Corrections[Index].ArrivalSeconds + ShownSeconds - Now;
		if (SecondsLeft <= 0.0)
		{
			break;
		}
		if (Corrections[Index].bCausedByTeleport)
		{
			continue;
		}

		const FNetDemoHudSpan Text{ FString::Printf(TEXT("SERVER CORRECTION  %.0f cm"),
			FMath::Max(1.f, Corrections[Index].JumpDistance)), NetDemoHudColors::Bad };
		Position.Y += HudCanvas.DrawCaption({ { { Text }, Font } }, { Position, FVector2D::ZeroVector }, SecondsLeft / ShownSeconds).Y;
		Position.Y += HudCanvas.Scaled(4.f);
		++NumShown;
	}
}

void ANetDemoHUD::DrawConnectionLost(FNetDemoHudCanvas& HudCanvas) const
{
	constexpr double NoticeableSeconds = 0.2;

	const APlayerController* PlayerController = GetOwningPlayerController();
	const UNetConnection* Connection = PlayerController ? PlayerController->GetNetConnection() : nullptr;
	const double SilentSeconds = Connection && Connection->LastReceiveRealtime > 0.0
		? FPlatformTime::Seconds() - Connection->LastReceiveRealtime
		: 0.0;
	// A long frame is a pause of this PC and not of the network, so it does not count.
	if (SilentSeconds - GetWorld()->DeltaRealTimeSeconds > NoticeableSeconds)
	{
		// Above the character's head, which stands in the middle of the screen.
		const FNetDemoHudSpan Text{ FString::Printf(TEXT("CONNECTION LOST  %.1f s"), SilentSeconds), NetDemoHudColors::Bad };
		HudCanvas.DrawCaption({ { { Text }, HudCanvas.MakeFont(HugeFont, true) } },
			{ FVector2D(HudCanvas.GetWidth() * 0.5, HudCanvas.GetHeight() * 0.2), FVector2D(0.5, 0.0) });
	}
}

void ANetDemoHUD::DrawTally(FNetDemoHudCanvas& HudCanvas) const
{
	const UNetDemoDashHistory& Dashes = *GetWorld()->GetSubsystem<UNetDemoDashHistory>();
	const auto Describe = [&Dashes](bool bAfter) -> FNetDemoHudSpan
	{
		const FNetDemoDashTally Tally = Dashes.CountDashes(bAfter);
		const TCHAR* Mode = bAfter ? TEXT("AFTER") : TEXT("BEFORE");
		return Tally.NumDashes > 0
			? FNetDemoHudSpan{ FString::Printf(TEXT("%s %d of %d"), Mode, Tally.NumPulledBack, Tally.NumDashes),
				Tally.NumPulledBack > 0 ? NetDemoHudColors::Bad : NetDemoHudColors::Good }
			: FNetDemoHudSpan{ FString::Printf(TEXT("%s no dashes yet"), Mode), NetDemoHudColors::Dim };
	};

	const FNetDemoHudSpan Title{ TEXT("Dashes pulled back:  ") };
	const FNetDemoHudSpan Separator{ TEXT("  \u00B7  "), NetDemoHudColors::Dim };
	HudCanvas.DrawCaption({ { { Title, Describe(false), Separator, Describe(true) }, HudCanvas.MakeFont(TallyFont, true) } },
		{ FVector2D(HudCanvas.GetWidth() * 0.5, HudCanvas.GetHeight() - HudCanvas.Scaled(Margin + HintHeight)), FVector2D(0.5, 1.0) });
}

void ANetDemoHUD::DrawKeys(FNetDemoHudCanvas& HudCanvas) const
{
	const FNetDemoHudSpan Keys{
		TEXT("Q dash \u00B7 Space jump \u00B7 M before/after \u00B7 1 2 3 network \u00B7 B drop connection"), NetDemoHudColors::Dim };
	HudCanvas.DrawCaption({ { { Keys }, HudCanvas.MakeFont(SmallFont) } },
		{ FVector2D(HudCanvas.GetWidth() * 0.5, HudCanvas.GetHeight() - HudCanvas.Scaled(Margin)), FVector2D(0.5, 1.0) });
}

void ANetDemoHUD::DrawTimeline(FNetDemoHudCanvas& HudCanvas) const
{
	if (const APlayerState* PlayerState = GetOwningPlayerController()->PlayerState)
	{
		const FVector2D Corner(HudCanvas.GetWidth() - HudCanvas.Scaled(Margin), HudCanvas.GetHeight() - HudCanvas.Scaled(Margin));
		NetDemoDashTimeline::Draw(HudCanvas, *GetWorld(), PlayerState->GetPlayerId(), { Corner, FVector2D(1.0, 1.0) });
	}
}

void ANetDemoHUD::DrawOwnCharacter(FNetDemoHudCanvas& HudCanvas) const
{
	if (const ANetDemoCharacter* Character = Cast<ANetDemoCharacter>(GetOwningPawn()))
	{
		const float Edge = HudCanvas.Scaled(Margin);
		HudCanvas.DrawRows(NetDemoStatePanel::DescribeOwnCharacter(*Character, *GetOwningPlayerController()),
			HudCanvas.MakeFont(SmallFont), { FVector2D(HudCanvas.GetWidth() - Edge, Edge), FVector2D(1.0, 0.0) });
	}
}

void ANetDemoHUD::DrawOtherCharacters(FNetDemoHudCanvas& HudCanvas)
{
	for (TActorIterator<ANetDemoCharacter> It(GetWorld()); It; ++It)
	{
		const UAbilitySystemComponent* AbilitySystem = It->GetAbilitySystemComponent();
		const FVector ScreenPosition = Project(It->GetActorLocation() + FVector(0.f, 0.f, 120.f));
		const bool bOnScreen = ScreenPosition.Z > 0.f && ScreenPosition.X > 0.f && ScreenPosition.X < HudCanvas.GetWidth();
		if (*It != GetOwningPawn() && AbilitySystem && bOnScreen)
		{
			HudCanvas.DrawRows({ { { NetDemoStatePanel::DescribeOtherCharacter(*AbilitySystem) } } }, HudCanvas.MakeFont(SmallFont),
				{ FVector2D(ScreenPosition), FVector2D(0.5, 1.0) });
		}
	}
}

void ANetDemoHUD::DrawCrosshair()
{
	// Attacks follow the centre of the screen.
	const float CenterX = Canvas->ClipX * 0.5f;
	const float CenterY = Canvas->ClipY * 0.5f;
	DrawLine(CenterX - 8.f, CenterY, CenterX + 8.f, CenterY, FLinearColor::White, 1.5f);
	DrawLine(CenterX, CenterY - 8.f, CenterX, CenterY + 8.f, FLinearColor::White, 1.5f);
}
