#pragma once

#include "GameFramework/HUD.h"
#include "NetDemoHUD.generated.h"

class UAbilitySystemComponent;
struct FGameplayTagContainer;
struct FNetDemoHudColumn;

/**
 * Draws the numbers the project is about: the state of the connection, the local character's attributes, tags, effects
 * and abilities, the stopwatch records, and a short line above every other character.
 * Exists on each client for its own player only. Every frame it reads the ability system and the measurement subsystems
 * and changes nothing; no gameplay class knows it exists.
 */
UCLASS()
class ANetDemoHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

private:
	void DrawNetwork(FNetDemoHudColumn& Column) const;
	void DrawStopwatch(FNetDemoHudColumn& Column) const;
	void DrawAttributes(FNetDemoHudColumn& Column, const UAbilitySystemComponent& AbilitySystem) const;
	void DrawTags(FNetDemoHudColumn& Column, const UAbilitySystemComponent& AbilitySystem) const;
	void DrawEffects(FNetDemoHudColumn& Column, const UAbilitySystemComponent& AbilitySystem) const;
	void DrawAbilities(FNetDemoHudColumn& Column, const UAbilitySystemComponent& AbilitySystem) const;
	void DrawOtherCharacters();
	void DrawCrosshair();

	/** The keys bound to an ability's input tag, as text; empty for an ability no key starts. */
	FString DescribeKeys(const FGameplayTagContainer& SpecTags) const;
};
