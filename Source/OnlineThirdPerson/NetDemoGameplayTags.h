#pragma once

#include "NativeGameplayTags.h"

/**
 * Gameplay tags that C++ refers to by name.
 * Tags that only assets use (input tags, ability tags, cooldown tags) live in Config/DefaultGameplayTags.ini.
 */
namespace NetDemoTags
{
	UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Dead);
	UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Stunned);
	UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Exhausted);
	UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Sprinting);

	UE_DECLARE_GAMEPLAY_TAG_EXTERN(Event_Health_Depleted);
	UE_DECLARE_GAMEPLAY_TAG_EXTERN(Event_Stamina_Depleted);
}
