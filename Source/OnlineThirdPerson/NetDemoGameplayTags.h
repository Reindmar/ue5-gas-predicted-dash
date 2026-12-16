#pragma once

#include "NativeGameplayTags.h"

/**
 * Gameplay tags that C++ refers to by name.
 * Tags that only assets use (input, ability and cooldown tags, most states) live in Config/DefaultGameplayTags.ini.
 */
namespace NetDemoTags
{
	UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Dead);
	UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Sprinting);

	UE_DECLARE_GAMEPLAY_TAG_EXTERN(Request_InMoves);

	UE_DECLARE_GAMEPLAY_TAG_EXTERN(Data_Duration);

	UE_DECLARE_GAMEPLAY_TAG_EXTERN(Event_Health_Depleted);
	UE_DECLARE_GAMEPLAY_TAG_EXTERN(Event_Stamina_Depleted);
}
