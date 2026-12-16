#include "NetDemoGameplayTags.h"

namespace NetDemoTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Dead, "State.Dead",
		"The character is dead: no movement, no abilities, no damage or healing.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Sprinting, "State.Sprinting",
		"Set by the server's movement while the character is actually sprinting.");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Request_InMoves, "Request.InMoves",
		"Marks an activation RPC whose request also travels inside character moves; the server waits for the move.");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Data_Duration, "Data.Duration",
		"SetByCaller: seconds an effect lasts, given by the ability that applies it.");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_Health_Depleted, "Event.Health.Depleted",
		"Sent on the server when Health reaches zero.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_Stamina_Depleted, "Event.Stamina.Depleted",
		"Sent on the server when Stamina reaches zero.");
}
