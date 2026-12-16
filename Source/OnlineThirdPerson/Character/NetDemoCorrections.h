#pragma once

#include "CoreMinimal.h"

class ACharacter;
class FNetworkPredictionData_Server_Character;
class FSavedMove_Character;
class UCharacterMovementComponent;

/**
 * Work-arounds for three places where the engine makes a correction worse when a Root Motion Source (a dash) is involved.
 *
 * Why they are needed. After a correction the owning client stands where the server put it and replays the moves the server
 * has not answered yet. The replay should change nothing but the mistake that was corrected. With the stock code the
 * character jumps by metres although client and server disagreed by centimetres, or by nothing at all
 * ("Tools\RunPieTest.bat replay" shows 250-300 cm without these functions and 0 with them).
 *
 * The engine is not modified: UNetDemoCharacterMovementComponent and FNetDemoSavedMove call these functions from their
 * overrides. They are needed in both modes of the project. Line numbers are those of Unreal Engine 5.8.
 */
namespace NetDemoCorrections
{
	/**
	 * Owning client, before replaying a move that was recorded without root motion: ends the dash of the move before it.
	 *
	 * The engine puts back the root motion a move was recorded with, but does nothing for a move recorded without any, unless
	 * the correction itself carried root motion (FSavedMove_Character::PrepMoveFor, CharacterMovementComponent.cpp:13326), and
	 * it drops finished sources only outside replays (PerformMovement, :2847). So every move made after the dash would be
	 * replayed at the speed of the dash.
	 */
	void EndEarlierRootMotion(ACharacter& Character, const FSavedMove_Character& ReplayedMove);

	/**
	 * Server, after simulating a move: removes root motion that has run out and applies its finish velocity right away.
	 *
	 * The engine does so only when the next move begins (PerformMovement, :2847). A correction of the dash's last move is
	 * sent in between, as one "during root motion", and from such a correction the client takes no horizontal velocity
	 * (ClientHandleMoveResponse, :10995): the replay would start from a standstill. For the server's own movement this is
	 * the same clamp a moment earlier, as long as the dash's speed limit is not below the jump speed.
	 */
	void RemoveFinishedRootMotion(UCharacterMovementComponent& Movement, float DeltaTime);

	/**
	 * Server, before comparing a move with the client's position: lets the last of several moves in one frame be answered.
	 *
	 * A correction carries the position after the corrected move, but the root motion of the moment it is sent, at the end of
	 * the frame (GetRootMotionSourceGroup, :11044). The engine means the newest move of a frame to be the one it answers, but
	 * recognises "the same frame" by comparing a float, LastUpdateTime, with a double, the world's time (:10204). They almost
	 * never match, and the client gets the position of one move with the dash time of the next.
	 */
	void AllowNewerAnswerInSameFrame(FNetworkPredictionData_Server_Character& ServerData, double WorldTimeSeconds);
}
