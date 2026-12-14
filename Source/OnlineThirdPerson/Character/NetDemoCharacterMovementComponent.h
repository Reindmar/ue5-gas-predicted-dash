#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "GameplayTagContainer.h"
#include "NetDemoCharacterMovementComponent.generated.h"

class UAbilitySystemComponent;

/**
 * Ties character movement to the ability system: speed and the permission to move come from attributes and state tags,
 * the wish to sprint travels inside every move, and the server reports actual sprinting back as the State.Sprinting tag.
 * Simulates on the owning client (prediction) and on the server (authority); other clients only read speed from it.
 * Because the sprint flag is part of the move itself, both sides apply it to the very same move; no separate RPC can
 * arrive early or late. What the flag cannot cover is the permission: tags and attributes reach the client by replication,
 * so when the server forbids sprinting (exhaustion, stun) the client keeps predicting the old speed for about one round
 * trip and is then corrected.
 */
UCLASS()
class UNetDemoCharacterMovementComponent : public UCharacterMovementComponent
{
	GENERATED_BODY()

public:
	/**
	 * Fired on every machine when a Root Motion Source starts to move this character: on the owning client when it
	 * predicts the move, on the server when it simulates the first such move, on other clients when the replicated
	 * source starts to act. Static, so a listener hears all characters of all worlds of the process (Play In Editor
	 * has several) and picks its own.
	 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRootMotionStarted, const UNetDemoCharacterMovementComponent& /*Movement*/);
	static FOnRootMotionStarted OnRootMotionStarted;

	/**
	 * Fired on every machine when this character leaves the ground, by a jump or by walking off an edge: on the owning
	 * client and on the server when they simulate that move, on other clients when the new movement mode replicates.
	 * Static for the same reason as OnRootMotionStarted.
	 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnLeftGround, const UNetDemoCharacterMovementComponent& /*Movement*/);
	static FOnLeftGround OnLeftGround;

	/**
	 * Fired on the owning client once per frame in which the server corrected the character's position, after the
	 * unacknowledged moves were replayed. Corrections that arrive in one frame make one jump and one event.
	 * JumpDistance is how far the character then stands from where it stood before.
	 */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnPositionCorrected, const UNetDemoCharacterMovementComponent& /*Movement*/, float /*JumpDistance*/);
	static FOnPositionCorrected OnPositionCorrected;

	/**
	 * Owning client only: says whether the player wants to sprint.
	 * Reaches the server as a bit in each ServerMovePacked (unreliable). A lost move does not lose the request, because every
	 * following move repeats the bit.
	 */
	void SetSprintInput(bool bNewWantsToSprint);

	/** True while the sprint request of the current move is granted by this machine's tags. */
	bool IsSprinting() const;

	/** True while the ability system has one of MovementBlockedTags. */
	bool IsMovementBlocked() const;

	virtual float GetMaxSpeed() const override;
	virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;

protected:
	using Super::OnClientCorrectionReceived;

	virtual void UpdateFromCompressedFlags(uint8 Flags) override;
	virtual void OnClientCorrectionReceived(FNetworkPredictionData_Client_Character& ClientData, float TimeStamp, FVector NewLocation,
		FVector NewVelocity, FMovementBaseInterfaceData* NewMovementBaseInterfaceData, FName NewBaseBoneName, bool bHasBase,
		bool bBaseRelativePosition, uint8 ServerMovementMode, FVector ServerGravityDirection) override;
	virtual bool ClientUpdatePositionAfterServerUpdate() override;
	virtual void OnMovementUpdated(float DeltaSeconds, const FVector& OldLocation, const FVector& OldVelocity) override;
	virtual void OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode) override;

private:
	friend class FNetDemoSavedMove;

	UAbilitySystemComponent* GetAbilitySystem() const;

	/** Ground speed while sprinting, as a multiple of the MoveSpeed attribute. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities", meta = (ClampMin = "1.0"))
	float SprintSpeedMultiplier = 1.6f;

	/** While the owner's ability system has any of these tags the character cannot move or jump. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities")
	FGameplayTagContainer MovementBlockedTags;

	/** While the owner's ability system has any of these tags a sprint request is not granted. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities")
	FGameplayTagContainer SprintBlockedTags;

	/** The sprint request of the move being simulated: player input on the owning client, the move's flag on the server. */
	uint8 bWantsToSprint : 1 = false;

	/** Server only: whether State.Sprinting is currently set on the ability system. */
	uint8 bSprintTagPublished : 1 = false;

	/** Whether a Root Motion Source was moving the character at the last movement update. */
	uint8 bRootMotionWasActive : 1 = false;

	/** Owning client: a correction has arrived and its replay has not happened yet. */
	uint8 bCorrectionPending : 1 = false;

	/** Owning client: where the character stood when the pending correction arrived. */
	FVector LocationBeforeCorrection = FVector::ZeroVector;

	mutable TWeakObjectPtr<UAbilitySystemComponent> CachedAbilitySystem;
};
