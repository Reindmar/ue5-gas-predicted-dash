#include "UI/NetDemoStatePanel.h"

#include "AbilitySystem/NetDemoAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "Character/NetDemoCharacter.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "Input/NetDemoInputConfig.h"

namespace
{
	/** "GA_SlowShot_C" -> "Slow Shot", "GE_Stamina_Regeneration_C" -> "Stamina Regeneration". */
	FString DescribeAsset(const UObject& ClassDefaultObject)
	{
		FString Name = ClassDefaultObject.GetClass()->GetName();
		Name.RemoveFromEnd(TEXT("_C"));
		FString Prefix;
		Name.Split(TEXT("_"), &Prefix, &Name);
		return FName::NameToDisplayString(Name.Replace(TEXT("_"), TEXT(" ")), false);
	}

	/** "State.Stunned" -> "Stunned", "Cooldown.Dash" -> "Dash Cooldown". */
	FString DescribeTag(const FGameplayTag& Tag)
	{
		FString Parent;
		FString Leaf = Tag.ToString();
		Leaf.Split(TEXT("."), &Parent, &Leaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		Leaf = FName::NameToDisplayString(Leaf, false);
		return Parent.IsEmpty() || Parent == TEXT("State") ? Leaf : Leaf + TEXT(" ") + Parent.Replace(TEXT("."), TEXT(" "));
	}

	FString DescribeTags(const FGameplayTagContainer& Tags)
	{
		return FString::JoinBy(Tags, TEXT(", "), &DescribeTag);
	}

	FString DescribeAttribute(const UAbilitySystemComponent& AbilitySystem, const FGameplayAttribute& Value, const FGameplayAttribute& Max)
	{
		return FString::Printf(TEXT("%.0f / %.0f"), AbilitySystem.GetNumericAttribute(Value), AbilitySystem.GetNumericAttribute(Max));
	}

	/** The keys bound to an ability's input tag; empty for an ability no key starts. */
	FString DescribeKeys(const FGameplayTagContainer& SpecTags, const UNetDemoInputConfig* InputConfig,
		const UEnhancedInputLocalPlayerSubsystem* InputSubsystem)
	{
		TArray<FString> KeyNames;
		if (InputConfig && InputSubsystem)
		{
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
		}
		return FString::Join(KeyNames, TEXT(" / "));
	}

	void AddTitle(TArray<FNetDemoHudRow>& Rows, const TCHAR* Title)
	{
		Rows.Add({ { Title }, NetDemoHudColors::Dim });
	}

	void AddAttributes(TArray<FNetDemoHudRow>& Rows, const UAbilitySystemComponent& AbilitySystem)
	{
		AddTitle(Rows, TEXT("ATTRIBUTES"));
		Rows.Add({ { FString::Printf(TEXT("Health %s   Stamina %s   Speed %.0f"),
			*DescribeAttribute(AbilitySystem, UNetDemoAttributeSet::GetHealthAttribute(), UNetDemoAttributeSet::GetMaxHealthAttribute()),
			*DescribeAttribute(AbilitySystem, UNetDemoAttributeSet::GetStaminaAttribute(), UNetDemoAttributeSet::GetMaxStaminaAttribute()),
			AbilitySystem.GetNumericAttribute(UNetDemoAttributeSet::GetMoveSpeedAttribute())) } });
	}

	void AddTags(TArray<FNetDemoHudRow>& Rows, const UAbilitySystemComponent& AbilitySystem)
	{
		FGameplayTagContainer OwnedTags;
		AbilitySystem.GetOwnedGameplayTags(OwnedTags);

		AddTitle(Rows, TEXT("TAGS"));
		Rows.Add({ { OwnedTags.IsEmpty() ? FString(TEXT("none")) : DescribeTags(OwnedTags) } });
	}

	void AddEffects(TArray<FNetDemoHudRow>& Rows, const UAbilitySystemComponent& AbilitySystem)
	{
		// The owning client gets its effects in full (Mixed replication), so durations can be shown here.
		AddTitle(Rows, TEXT("EFFECTS"));

		const float WorldTime = AbilitySystem.GetWorld()->GetTimeSeconds();
		for (const FActiveGameplayEffectHandle& Handle : AbilitySystem.GetActiveEffects(FGameplayEffectQuery()))
		{
			const FActiveGameplayEffect* Effect = AbilitySystem.GetActiveGameplayEffect(Handle);
			if (!Effect || !Effect->Spec.Def)
			{
				continue;
			}

			// Every cooldown is the same effect; the tag tells whose it is.
			const FString Name = Effect->Spec.DynamicGrantedTags.IsEmpty()
				? DescribeAsset(*Effect->Spec.Def)
				: DescribeTags(Effect->Spec.DynamicGrantedTags);

			// This client has applied the effect itself, ahead of the server.
			const bool bPredicted = Effect->ReplicationID == INDEX_NONE;
			FString State = Effect->bIsInhibited ? TEXT("paused") : TEXT("always on");
			if (Effect->GetDuration() > 0.f)
			{
				State = FString::Printf(TEXT("%.1f s left"), Effect->GetTimeRemaining(WorldTime));
			}
			else if (bPredicted)
			{
				// An instant effect: until the server confirms it, the client keeps it as one that can be taken back.
				State = TEXT("not confirmed yet");
			}
			Rows.Add({ { FString(), Name, State }, Effect->bIsInhibited ? NetDemoHudColors::Dim : NetDemoHudColors::Text });
		}
	}

	void AddAbilities(TArray<FNetDemoHudRow>& Rows, const UAbilitySystemComponent& AbilitySystem, const UNetDemoInputConfig* InputConfig,
		const UEnhancedInputLocalPlayerSubsystem* InputSubsystem)
	{
		AddTitle(Rows, TEXT("ABILITIES"));

		const FGameplayAbilityActorInfo* ActorInfo = AbilitySystem.AbilityActorInfo.Get();
		for (const FGameplayAbilitySpec& Spec : AbilitySystem.GetActivatableAbilities())
		{
			if (!Spec.Ability || !ActorInfo)
			{
				continue;
			}

			const UGameplayAbility* Instance = Spec.GetPrimaryInstance();
			const UGameplayAbility& Ability = Instance ? *Instance : *Spec.Ability;
			const FString Keys = DescribeKeys(Spec.GetDynamicSpecSourceTags(), InputConfig, InputSubsystem);

			FString State = TEXT("ready");
			FLinearColor Color = NetDemoHudColors::Text;
			if (Spec.IsActive())
			{
				State = TEXT("active");
				Color = NetDemoHudColors::Good;
			}
			else if (const float Cooldown = Ability.GetCooldownTimeRemaining(ActorInfo); Cooldown > 0.f)
			{
				State = FString::Printf(TEXT("ready in %.1f s"), Cooldown);
				Color = NetDemoHudColors::Dim;
			}
			else if (Keys.IsEmpty())
			{
				State = TEXT("started by the server");
				Color = NetDemoHudColors::Dim;
			}
			else if (!Ability.CanActivateAbility(Spec.Handle, ActorInfo))
			{
				State = TEXT("blocked");
				Color = NetDemoHudColors::Dim;
			}
			Rows.Add({ { Keys, DescribeAsset(*Spec.Ability), State }, Color });
		}
	}
}

TArray<FNetDemoHudRow> NetDemoStatePanel::DescribeOwnCharacter(const ANetDemoCharacter& Character, const APlayerController& PlayerController)
{
	TArray<FNetDemoHudRow> Rows;
	if (const UAbilitySystemComponent* AbilitySystem = Character.GetAbilitySystemComponent())
	{
		AddAttributes(Rows, *AbilitySystem);
		AddTags(Rows, *AbilitySystem);
		AddEffects(Rows, *AbilitySystem);
		AddAbilities(Rows, *AbilitySystem, Character.GetAbilityInputConfig(),
			ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PlayerController.GetLocalPlayer()));
	}
	return Rows;
}

FString NetDemoStatePanel::DescribeOtherCharacter(const UAbilitySystemComponent& AbilitySystem)
{
	FGameplayTagContainer OwnedTags;
	AbilitySystem.GetOwnedGameplayTags(OwnedTags);

	FString Text = TEXT("Other player   health ")
		+ DescribeAttribute(AbilitySystem, UNetDemoAttributeSet::GetHealthAttribute(), UNetDemoAttributeSet::GetMaxHealthAttribute());
	return OwnedTags.IsEmpty() ? Text : Text + TEXT("   ") + DescribeTags(OwnedTags);
}
