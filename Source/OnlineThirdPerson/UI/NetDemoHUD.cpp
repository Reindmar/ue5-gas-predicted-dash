#include "UI/NetDemoHUD.h"

#include "AbilitySystem/NetDemoAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Character/NetDemoCharacter.h"
#include "Engine/Canvas.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Input/NetDemoInputConfig.h"
#include "Measurement/NetDemoCorrectionCounter.h"
#include "Measurement/NetDemoStopwatch.h"
#include "NetDemoMode.h"

namespace
{
	const FLinearColor TitleColor(1.f, 0.82f, 0.25f);
	const FLinearColor GoodColor(0.45f, 1.f, 0.45f);
	const FLinearColor BadColor(1.f, 0.45f, 0.4f);
	const FLinearColor DimColor(0.75f, 0.75f, 0.75f);

	/** "GA_Dash_C" -> "GA_Dash". */
	FString AssetName(const UObject& ClassDefaultObject)
	{
		FString Name = ClassDefaultObject.GetClass()->GetName();
		Name.RemoveFromEnd(TEXT("_C"));
		return Name;
	}

	/** "InputTag.Ability.Dash" -> "Dash". */
	FString LastTagPart(const FGameplayTag& Tag)
	{
		FString Left;
		FString Right;
		const FString Full = Tag.ToString();
		return Full.Split(TEXT("."), &Left, &Right, ESearchCase::IgnoreCase, ESearchDir::FromEnd) ? Right : Full;
	}
}

/** A column of text lines that grows downwards. Every line gets a dark plate behind it, so it reads on any background. */
struct FNetDemoHudColumn
{
	AHUD& Hud;
	float X;
	float Y;
	float Scale;

	void Line(const FString& Text, const FLinearColor& Color = FLinearColor::White)
	{
		float Width = 0.f;
		float Height = 0.f;
		Hud.GetTextSize(Text, Width, Height, nullptr, Scale);
		Hud.DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 4.f, Y, Width + 8.f, Height);
		Hud.DrawText(Text, Color, X, Y, nullptr, Scale);
		Y += Height;
	}

	/** One line made of cells that start at fixed offsets from the column's left edge, so rows form a table. */
	void Row(TConstArrayView<FString> Cells, TConstArrayView<float> Offsets, const FLinearColor& Color = FLinearColor::White)
	{
		float LastWidth = 0.f;
		float Height = 0.f;
		Hud.GetTextSize(Cells.Last(), LastWidth, Height, nullptr, Scale);
		Hud.DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 4.f, Y, Offsets.Last() * Scale + LastWidth + 8.f, Height);
		for (int32 Index = 0; Index < Cells.Num(); ++Index)
		{
			Hud.DrawText(Cells[Index], Color, X + Offsets[Index] * Scale, Y, nullptr, Scale);
		}
		Y += Height;
	}

	void Gap()
	{
		Y += 8.f * Scale;
	}
};

void ANetDemoHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!Canvas)
	{
		return;
	}

	// First what belongs to the world, so the column of numbers is never covered by it.
	DrawOtherCharacters();
	DrawCrosshair();

	// The text keeps its share of the screen in a small window and in a full-screen one.
	const float Scale = FMath::Clamp(Canvas->ClipY / 720.f, 1.f, 1.8f);
	FNetDemoHudColumn Column{ *this, 16.f, 16.f, Scale };

	DrawNetwork(Column);
	DrawStopwatch(Column);

	if (const UAbilitySystemComponent* AbilitySystem = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwningPawn()))
	{
		DrawAttributes(Column, *AbilitySystem);
		DrawTags(Column, *AbilitySystem);
		DrawEffects(Column, *AbilitySystem);
		DrawAbilities(Column, *AbilitySystem);
	}
}

void ANetDemoHUD::DrawNetwork(FNetDemoHudColumn& Column) const
{
	const APlayerController* PlayerController = GetOwningPlayerController();
	const APlayerState* PlayerState = PlayerController ? PlayerController->PlayerState : nullptr;
	const UNetConnection* Connection = PlayerController ? PlayerController->GetNetConnection() : nullptr;
	const UNetDemoCorrectionCounter* Corrections = GetWorld()->GetSubsystem<UNetDemoCorrectionCounter>();

	Column.Line(NetDemoMode::SendsActivationInMoves()
		? TEXT("MODE  after: the dash request also travels inside moves (netdemo.Mode 1)")
		: TEXT("MODE  before: the dash request is a reliable RPC only (netdemo.Mode 0)"), TitleColor);
	Column.Line(TEXT("NETWORK"), TitleColor);
	Column.Line(FString::Printf(TEXT("ping %.0f ms   packets lost: in %.0f%%  out %.0f%%"),
		PlayerState ? PlayerState->GetPingInMilliseconds() : 0.f,
		Connection ? Connection->GetInLossPercentage().GetAvgLossPercentage() * 100.f : 0.f,
		Connection ? Connection->GetOutLossPercentage().GetAvgLossPercentage() * 100.f : 0.f));
	Column.Line(FString::Printf(TEXT("position corrections in the last %.0f s: %d, largest jump %.0f cm"),
		UNetDemoCorrectionCounter::WindowSeconds,
		Corrections ? Corrections->GetRecentCount() : 0,
		Corrections ? Corrections->GetRecentLargestJump() : 0.f));

#if DO_ENABLE_NET_TEST
	if (Connection)
	{
		// What the engine's NetEmulation.* console commands have set on this client's connection.
		const FPacketSimulationSettings& Emulation = Connection->PacketSimulationSettings;
		Column.Line(FString::Printf(TEXT("emulation on this client: outgoing lag %d ms, loss %d%%   incoming lag %d ms, loss %d%%"),
			Emulation.PktLag, Emulation.PktLoss, Emulation.PktIncomingLagMax, Emulation.PktIncomingLoss), DimColor);
	}
#endif
	Column.Gap();
}

void ANetDemoHUD::DrawStopwatch(FNetDemoHudColumn& Column) const
{
	const UNetDemoStopwatch* Stopwatch = GetWorld()->GetSubsystem<UNetDemoStopwatch>();
	const APlayerController* PlayerController = GetOwningPlayerController();
	if (!Stopwatch || !PlayerController)
	{
		return;
	}

	Column.Line(TEXT("STOPWATCH  a dash or a jump starts on: the presser's client, the server, the other client"), TitleColor);
	if (Stopwatch->GetRecentRecords().IsEmpty())
	{
		Column.Line(TEXT("no dash or jump yet"), DimColor);
	}
	for (const FNetDemoStopwatchRecord& Record : Stopwatch->GetRecentRecords())
	{
		const bool bMine = PlayerController->PlayerState && Record.PlayerId == PlayerController->PlayerState->GetPlayerId();
		Column.Line(FString::Printf(TEXT("%s %s:  client %s   server %s   other client %s"),
			bMine ? TEXT("my") : TEXT("their"),
			Record.InputTag.IsValid() ? *LastTagPart(Record.InputTag) : *Record.Movement.ToString(),
			*Record.DescribeMark(Record.OwnerSeconds),
			*Record.DescribeMark(Record.ServerSeconds),
			*Record.DescribeMark(Record.ObserverSeconds)));
	}
	Column.Gap();
}

void ANetDemoHUD::DrawAttributes(FNetDemoHudColumn& Column, const UAbilitySystemComponent& AbilitySystem) const
{
	Column.Line(TEXT("ATTRIBUTES"), TitleColor);
	Column.Line(FString::Printf(TEXT("health %.0f / %.0f   stamina %.0f / %.0f   move speed %.0f"),
		AbilitySystem.GetNumericAttribute(UNetDemoAttributeSet::GetHealthAttribute()),
		AbilitySystem.GetNumericAttribute(UNetDemoAttributeSet::GetMaxHealthAttribute()),
		AbilitySystem.GetNumericAttribute(UNetDemoAttributeSet::GetStaminaAttribute()),
		AbilitySystem.GetNumericAttribute(UNetDemoAttributeSet::GetMaxStaminaAttribute()),
		AbilitySystem.GetNumericAttribute(UNetDemoAttributeSet::GetMoveSpeedAttribute())));
	Column.Gap();
}

void ANetDemoHUD::DrawTags(FNetDemoHudColumn& Column, const UAbilitySystemComponent& AbilitySystem) const
{
	FGameplayTagContainer OwnedTags;
	AbilitySystem.GetOwnedGameplayTags(OwnedTags);

	Column.Line(TEXT("TAGS"), TitleColor);
	Column.Line(OwnedTags.IsEmpty() ? FString(TEXT("none")) : OwnedTags.ToStringSimple(), OwnedTags.IsEmpty() ? DimColor : FLinearColor::White);
	Column.Gap();
}

void ANetDemoHUD::DrawEffects(FNetDemoHudColumn& Column, const UAbilitySystemComponent& AbilitySystem) const
{
	// The owning client gets its effects in full (Mixed replication), so durations can be shown here.
	Column.Line(TEXT("EFFECTS"), TitleColor);

	const float WorldTime = GetWorld()->GetTimeSeconds();
	for (const FActiveGameplayEffectHandle& Handle : AbilitySystem.GetActiveEffects(FGameplayEffectQuery()))
	{
		const FActiveGameplayEffect* Effect = AbilitySystem.GetActiveGameplayEffect(Handle);
		if (!Effect || !Effect->Spec.Def)
		{
			continue;
		}

		FString Text = AssetName(*Effect->Spec.Def);
		if (!Effect->Spec.DynamicGrantedTags.IsEmpty())
		{
			// Every cooldown is the same effect; the tag tells whose it is.
			Text += FString::Printf(TEXT(" (%s)"), *Effect->Spec.DynamicGrantedTags.ToStringSimple());
		}
		Text += Effect->GetDuration() > 0.f
			? FString::Printf(TEXT("   %.1f of %.1f s left"), Effect->GetTimeRemaining(WorldTime), Effect->GetDuration())
			: FString(TEXT("   until removed"));
		if (Effect->GetPeriod() > 0.f)
		{
			Text += FString::Printf(TEXT(", acts every %.1f s"), Effect->GetPeriod());
		}
		if (Effect->bIsInhibited)
		{
			Text += TEXT("   switched off by a tag");
		}

		// An effect this client applied itself, ahead of the server, has not come through replication yet.
		const bool bPredicted = Effect->ReplicationID == INDEX_NONE;
		if (bPredicted)
		{
			Text += TEXT("   predicted, waiting for the server");
		}
		Column.Line(Text, bPredicted ? GoodColor : (Effect->bIsInhibited ? DimColor : FLinearColor::White));
	}
	Column.Gap();
}

void ANetDemoHUD::DrawAbilities(FNetDemoHudColumn& Column, const UAbilitySystemComponent& AbilitySystem) const
{
	Column.Line(TEXT("ABILITIES"), TitleColor);

	const FGameplayAbilityActorInfo* ActorInfo = AbilitySystem.AbilityActorInfo.Get();
	for (const FGameplayAbilitySpec& Spec : AbilitySystem.GetActivatableAbilities())
	{
		if (!Spec.Ability || !ActorInfo)
		{
			continue;
		}

		const UGameplayAbility* Instance = Spec.GetPrimaryInstance();
		const UGameplayAbility& Ability = Instance ? *Instance : *Spec.Ability;
		const FString Keys = DescribeKeys(Spec.GetDynamicSpecSourceTags());

		FString State;
		FLinearColor Color = FLinearColor::White;
		const float Cooldown = Ability.GetCooldownTimeRemaining(ActorInfo);
		if (Spec.IsActive())
		{
			State = TEXT("ACTIVE");
			Color = GoodColor;
		}
		else if (Cooldown > 0.f)
		{
			State = FString::Printf(TEXT("cooldown %.1f s"), Cooldown);
			Color = BadColor;
		}
		else if (Keys.IsEmpty())
		{
			State = TEXT("started by the server on an event");
			Color = DimColor;
		}
		else if (!Ability.CanActivateAbility(Spec.Handle, ActorInfo))
		{
			State = TEXT("blocked (tags or cost)");
			Color = BadColor;
		}
		else
		{
			State = TEXT("ready");
		}

		Column.Row({ Keys.IsEmpty() ? FString(TEXT("-")) : Keys, AssetName(*Spec.Ability), State }, { 0.f, 90.f, 230.f }, Color);
	}
}

void ANetDemoHUD::DrawOtherCharacters()
{
	const APawn* OwnPawn = GetOwningPawn();
	for (TActorIterator<ANetDemoCharacter> It(GetWorld()); It; ++It)
	{
		const ANetDemoCharacter* Character = *It;
		const UAbilitySystemComponent* AbilitySystem = Character->GetAbilitySystemComponent();
		if (Character == OwnPawn || !AbilitySystem)
		{
			continue;
		}

		const FVector ScreenPosition = Project(Character->GetActorLocation() + FVector(0.f, 0.f, 120.f));
		if (ScreenPosition.Z <= 0.f)
		{
			continue;
		}

		// Other clients receive attributes and tags of this character, but not its effects.
		FGameplayTagContainer OwnedTags;
		AbilitySystem->GetOwnedGameplayTags(OwnedTags);
		const FString Text = FString::Printf(TEXT("health %.0f / %.0f   %s"),
			AbilitySystem->GetNumericAttribute(UNetDemoAttributeSet::GetHealthAttribute()),
			AbilitySystem->GetNumericAttribute(UNetDemoAttributeSet::GetMaxHealthAttribute()),
			*OwnedTags.ToStringSimple());

		float Width = 0.f;
		float Height = 0.f;
		GetTextSize(Text, Width, Height);
		FNetDemoHudColumn Label{ *this, static_cast<float>(ScreenPosition.X) - Width * 0.5f, static_cast<float>(ScreenPosition.Y) - Height, 1.f };
		Label.Line(Text);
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

FString ANetDemoHUD::DescribeKeys(const FGameplayTagContainer& SpecTags) const
{
	const ANetDemoCharacter* Character = Cast<ANetDemoCharacter>(GetOwningPawn());
	const APlayerController* PlayerController = GetOwningPlayerController();
	const UNetDemoInputConfig* InputConfig = Character ? Character->GetAbilityInputConfig() : nullptr;
	const UEnhancedInputLocalPlayerSubsystem* InputSubsystem = PlayerController
		? ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PlayerController->GetLocalPlayer())
		: nullptr;
	if (!InputConfig || !InputSubsystem)
	{
		return FString();
	}

	TArray<FString> KeyNames;
	for (const FNetDemoInputAction& Action : InputConfig->AbilityInputActions)
	{
		if (Action.InputAction && SpecTags.HasTagExact(Action.InputTag))
		{
			for (const FKey& Key : InputSubsystem->QueryKeysMappedToAction(Action.InputAction))
			{
				KeyNames.Add(Key.GetDisplayName(false).ToString());
			}
		}
	}
	return FString::Join(KeyNames, TEXT(" / "));
}
