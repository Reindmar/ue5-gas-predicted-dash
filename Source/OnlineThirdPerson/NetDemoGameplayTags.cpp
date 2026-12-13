#include "NetDemoGameplayTags.h"

namespace NetDemoTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Dead, "State.Dead", "The character is dead: no movement, no abilities, no damage.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Stunned, "State.Stunned", "The character cannot move or jump.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Exhausted, "State.Exhausted", "Stamina ran out: sprinting is denied until the tag is gone.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Sprinting, "State.Sprinting", "Set by the server's movement while the character is actually sprinting.");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_Health_Depleted, "Event.Health.Depleted", "Sent on the server when Health reaches zero.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_Stamina_Depleted, "Event.Stamina.Depleted", "Sent on the server when Stamina reaches zero.");
}
