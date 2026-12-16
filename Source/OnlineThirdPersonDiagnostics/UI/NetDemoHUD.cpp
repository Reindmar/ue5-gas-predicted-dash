#include "UI/NetDemoHUD.h"

#include "AbilitySystemComponent.h"
#include "Character/NetDemoCharacter.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Measurement/NetDemoCorrectionCounter.h"
#include "NetDemoMode.h"
#include "UI/NetDemoHudCanvas.h"
#include "UI/NetDemoStatePanel.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	/** Font sizes in points on a 1080-line screen. */
	constexpr float SmallFont = 11.f;

	/** The distance of everything from the edges of the screen. */
	constexpr float Margin = 20.f;
}

ANetDemoHUD::ANetDemoHUD()
{
	static const ConstructorHelpers::FObjectFinder<UFont> Roboto(TEXT("/Engine/EngineFonts/Roboto"));
	Typeface = Roboto.Object;
}

void ANetDemoHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!Canvas || !Typeface)
	{
		return;
	}

	// First what belongs to the world, so the panels are never covered by it.
	FNetDemoHudCanvas HudCanvas(*Canvas, *Typeface);
	DrawOtherCharacters(HudCanvas);
	DrawCrosshair();

	DrawNetwork(HudCanvas);
	DrawOwnCharacter(HudCanvas);
}

void ANetDemoHUD::DrawNetwork(FNetDemoHudCanvas& HudCanvas) const
{
	const APlayerController* PlayerController = GetOwningPlayerController();
	const APlayerState* PlayerState = PlayerController ? PlayerController->PlayerState : nullptr;
	const UNetConnection* Connection = PlayerController ? PlayerController->GetNetConnection() : nullptr;
	const UNetDemoCorrectionCounter* Corrections = GetWorld()->GetSubsystem<UNetDemoCorrectionCounter>();

	const float LossPercent = Connection ? Connection->GetInLossPercentage().GetAvgLossPercentage() * 100.f : 0.f;
	const FNetDemoHudRow Rows[] = {
		{ { NetDemoMode::IsAfter() ? TEXT("AFTER") : TEXT("BEFORE") } },
		{ { FString::Printf(TEXT("%.0f ms round trip, %.0f%% packets lost"), PlayerState ? PlayerState->GetPingInMilliseconds() : 0.f, LossPercent) } },
		{ { FString::Printf(TEXT("%d corrections in the last %.0f s, largest jump %.0f cm"),
			Corrections ? Corrections->GetRecentCount() : 0, UNetDemoCorrectionCounter::WindowSeconds,
			Corrections ? Corrections->GetRecentLargestJump() : 0.f) } } };
	const float Edge = HudCanvas.Scaled(Margin);
	HudCanvas.DrawRows(Rows, HudCanvas.MakeFont(SmallFont), { FVector2D(Edge, Edge), FVector2D::ZeroVector });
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
		if (*It != GetOwningPawn() && AbilitySystem && ScreenPosition.Z > 0.f)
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
