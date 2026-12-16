#include "Character/NetDemoCorrections.h"

#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/RootMotionSource.h"

void NetDemoCorrections::EndEarlierRootMotion(ACharacter& Character, const FSavedMove_Character& ReplayedMove)
{
	UCharacterMovementComponent& Movement = *Character.GetCharacterMovement();
	const FNetworkPredictionData_Client_Character& ClientData = *Movement.GetPredictionData_Client_Character();

	// Before the first replayed move the component still holds the root motion of the present, not of that moment. The move
	// that came before the first one is the corrected move itself.
	const bool bFirstReplayedMove = ClientData.SavedMoves[0].Get() == &ReplayedMove;
	FRootMotionSourceGroup EarlierRootMotion;
	if (!bFirstReplayedMove)
	{
		EarlierRootMotion = Movement.CurrentRootMotion;
	}
	else if (ClientData.LastAckedMove.IsValid())
	{
		EarlierRootMotion = ClientData.LastAckedMove->SavedRootMotion;
	}

	// Marked, so that a dash that was cut short ends here too and not only one that has run its full time.
	for (const TSharedPtr<FRootMotionSource>& Source : EarlierRootMotion.RootMotionSources)
	{
		Source->Status.SetFlag(ERootMotionSourceStatusFlags::MarkedForRemoval);
	}
	EarlierRootMotion.CleanUpInvalidRootMotion(ReplayedMove.DeltaTime, Character, Movement);
	Movement.CurrentRootMotion.Clear();
}

void NetDemoCorrections::RemoveFinishedRootMotion(UCharacterMovementComponent& Movement, float DeltaTime)
{
	FRootMotionSourceGroup& RootMotion = Movement.CurrentRootMotion;
	if (!RootMotion.HasActiveRootMotionSources())
	{
		return;
	}

	RootMotion.CleanUpInvalidRootMotion(DeltaTime, *Movement.GetCharacterOwner(), Movement);
	if (!RootMotion.HasActiveRootMotionSources())
	{
		// Also forgets that a source was setting the velocity. With that flag left on, the character would never brake.
		RootMotion.Clear();
	}
}

void NetDemoCorrections::AllowNewerAnswerInSameFrame(FNetworkPredictionData_Server_Character& ServerData, double WorldTimeSeconds)
{
	if (ServerData.LastUpdateTime == static_cast<float>(WorldTimeSeconds))
	{
		ServerData.LastUpdateTime = 0.f;
	}
}
