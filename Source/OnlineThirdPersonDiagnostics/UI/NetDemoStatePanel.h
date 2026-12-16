#pragma once

#include "UI/NetDemoHudCanvas.h"

class ANetDemoCharacter;
class APlayerController;
class UAbilitySystemComponent;
struct FGameplayTagContainer;

/**
 * Puts the state of an ability system into words for the HUD: attributes, tags, effects and abilities. Only reads.
 * Used on the client that shows the HUD.
 */
namespace NetDemoStatePanel
{
	/** Everything about the local player's own character. */
	TArray<FNetDemoHudRow> DescribeOwnCharacter(const ANetDemoCharacter& Character, const APlayerController& PlayerController);

	/** One line about another player's character: other clients receive its attributes and tags, but not its effects. */
	FString DescribeOtherCharacter(const UAbilitySystemComponent& AbilitySystem);
}
