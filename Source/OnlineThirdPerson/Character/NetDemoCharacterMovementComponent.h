#pragma once

#include "Character/NetDemoCharacterMoves.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameplayTagContainer.h"
#include "NetDemoCharacterMovementComponent.generated.h"

class UAbilitySystemComponent;

/**
 * Ties character moves to the ability system: speed and the permission to move come from attributes and state tags, the wish
 * to sprint and an ability activation request travel inside the moves, and the server reports actual sprinting back as a tag.
 * Simulates on the owning client (prediction) and on the server (authority); other clients only read speed from it.
 *
 * A dash over a bad network, in the order things happen:
 *   owning client   SendAbilityRequestInMoves    the dash has started here; every move now says so, and when;
 *                   CallServerMovePacked         every packet also repeats the last moves, in case they were lost;
 *   server          ServerMove_HandleMoveData    simulates the moves it has missed;
 *                   ServerMove_PerformMovement   starts the dash at the client's moment of the start;
 *                   CatchUpWithClient            after a longer silence, simulates the missed part of the dash;
 *   owning client   ClientHandleMoveResponse     the server has answered, the request stops travelling.
 * What a move and a packet look like is in NetDemoCharacterMoves.h, the work-arounds for corrections in NetDemoCorrections.h.
 *
 * The component announces what happens to the character through static events and does not know who listens.
 */
UCLASS()
class UNetDemoCharacterMovementComponent : public UCharacterMovementComponent
{
	GENERATED_BODY()

public:
	UNetDemoCharacterMovementComponent();

	/**
	 * Fired on every machine when a Root Motion Source starts to move this character: on the owning client when it
	 * predicts the move, on the server when it simulates the first such move, on other clients when the replicated
	 * source starts to act. Static, so a listener hears all characters of all worlds of the process (Play In Editor
	 * has several) and picks its own.
	 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRootMotionStarted, const UNetDemoCharacterMovementComponent& /*Movement*/);
	static ONLINETHIRDPERSON_API FOnRootMotionStarted OnRootMotionStarted;

	/**
	 * Fired on every machine when this character leaves the ground, by a jump or by walking off an edge: on the owning
	 * client and on the server when they simulate that move, on other clients when the new movement mode replicates.
	 * Static for the same reason as OnRootMotionStarted.
	 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnLeftGround, const UNetDemoCharacterMovementComponent& /*Movement*/);
	static ONLINETHIRDPERSON_API FOnLeftGround OnLeftGround;

	/**
	 * Fired on the owning client once per frame in which the server corrected the character's position, after the
	 * unanswered moves were replayed. Corrections that arrive in one frame make one jump and one event.
	 * JumpDistance is how far the character then stands from where it stood before. ErrorDistance is how far apart client
	 * and server were in the corrected move: the mistake the jump makes up for, so a longer jump is the replay's own fault.
	 * SecondsSinceMove is how long ago the client made that move: the answer is late by the ping.
	 */
	DECLARE_MULTICAST_DELEGATE_FourParams(FOnPositionCorrected, const UNetDemoCharacterMovementComponent& /*Movement*/, float /*JumpDistance*/,
		float /*ErrorDistance*/, float /*SecondsSinceMove*/);
	static ONLINETHIRDPERSON_API FOnPositionCorrected OnPositionCorrected;

	/**
	 * Server only: fired for every move from the owning client that carries a request, right before the server
	 * simulates that move. One request arrives many times; telling the copies apart is the listener's job.
	 */
	DECLARE_DELEGATE_OneParam(FOnAbilityRequestReceived, const FNetDemoMoveAbilityRequest& /*Request*/);
	FOnAbilityRequestReceived OnAbilityRequestReceived;

	/**
	 * Owning client only: says whether the player wants to sprint.
	 * Reaches the server as a bit in each ServerMovePacked (unreliable). A lost move does not lose the request, because
	 * every following move repeats the bit, and no separate RPC can arrive earlier or later than the move it belongs to.
	 */
	void SetSprintInput(bool bNewWantsToSprint);

	/**
	 * Owning client only: puts an ability activation request into the moves this client makes from now on, starting with
	 * the first move the started ability can affect. Called by the ability system right after it started the ability locally.
	 * Reaches the server inside ServerMovePacked (unreliable). Every new move repeats the request until the server
	 * answers a move that carried it, so a lost packet delays the request only until the next one, about a frame.
	 */
	void SendAbilityRequestInMoves(const FNetDemoMoveAbilityRequest& Request);

	/** Owning client only: the request that still travels in moves; invalid when the server has answered it. */
	const FNetDemoMoveAbilityRequest& GetUnansweredAbilityRequest() const { return UnansweredAbilityRequest; }

	virtual float GetMaxSpeed() const override;
	virtual bool CanAttemptJump() const override;
	virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;

	/**
	 * Called by the engine when the pawn changes hands: it forgets its moves and the client's clock starts anew. What this
	 * class remembers about moves goes with them.
	 */
	virtual void ResetPredictionData_Client() override;
	virtual void ResetPredictionData_Server() override;

protected:
	// The engine keeps older versions of these two functions under the same names.
	using Super::OnClientCorrectionReceived;
	using Super::ServerMoveHandleClientError;

	/**
	 * Owning client: called by the engine to send a move (ServerMovePacked, unreliable). During a dash, and until the server
	 * has answered its last move, the packet also repeats the last few moves, so the next packet that arrives brings the lost
	 * ones as well. Losing more moves in a row than a packet repeats (8) still makes the server cover the gap with one long
	 * step, as it does in plain walking.
	 */
	virtual void CallServerMovePacked(const FSavedMove_Character* NewMove, const FSavedMove_Character* PendingMove, const FSavedMove_Character* OldMove) override;

	/**
	 * Owning client: the server's answer to a move, an acknowledgement or a correction (unreliable). Stops the repeating of
	 * the request once the answered move is one that carried it. If the answer is lost, the request keeps travelling until a
	 * later answer arrives.
	 */
	virtual void ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse) override;

	/** Owning client: a correction has arrived. Notes where the character stands before the engine moves it. */
	virtual void OnClientCorrectionReceived(FNetworkPredictionData_Client_Character& ClientData, float TimeStamp, FVector NewLocation,
		FVector NewVelocity, FMovementBaseInterfaceData* NewMovementBaseInterfaceData, FName NewBaseBoneName, bool bHasBase,
		bool bBaseRelativePosition, uint8 ServerMovementMode, FVector ServerGravityDirection) override;

	/** Owning client: replays the unanswered moves after a correction and reports how far the character was moved by it. */
	virtual bool ClientUpdatePositionAfterServerUpdate() override;

	/**
	 * Server: called by the engine for each packet of moves. Simulates the repeated moves that were lost the first
	 * time and skips the ones it already has, then lets the engine simulate the new ones.
	 */
	virtual void ServerMove_HandleMoveData(const FCharacterNetworkMoveDataContainer& MoveDataContainer) override;

	/**
	 * Server: called for each move read out of a packet, by the engine for its own and by ServerMove_HandleMoveData for the
	 * repeated ones. Starts the ability the move asks for at the moment the client started it, then lets the engine simulate
	 * the move.
	 */
	virtual void ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData) override;

	/** Server: compares the client's position after a move with the server's and prepares the answer, sent at the end of the frame. */
	virtual void ServerMoveHandleClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel, const FVector& RelativeClientLocation,
		FMovementBaseInterfaceData* ClientMovementBaseInterfaceData, FName ClientBaseBoneName, uint8 ClientMovementMode) override;

	/** Simulates one received move on the server, or one replayed move on the owning client. */
	virtual void MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags, const FVector& NewAccel) override;
	virtual void UpdateFromCompressedFlags(uint8 Flags) override;

	virtual void OnMovementUpdated(float DeltaSeconds, const FVector& OldLocation, const FVector& OldVelocity) override;
	virtual void OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode) override;

private:
	// Reads bWantsToSprint and UnansweredAbilityRequest, which a new move takes along.
	friend class FNetDemoSavedMove;

	/**
	 * True while the sprint request of the current move is granted by this machine's tags.
	 * For one move the request is the same on client and server; the tags are not. They reach the client by replication,
	 * so after the server forbids sprinting (exhaustion, stun) the client predicts the old speed for about one round
	 * trip and is then corrected.
	 */
	bool IsSprinting() const;

	/** True while the ability system has one of MovementBlockedTags. */
	bool IsMovementBlocked() const;

	/** Owning client: whether the packet about to be sent should repeat recent moves. */
	bool ShouldRepeatMoves();

	/** Server: when the requested ability started inside the step of this move, simulates the part of the step before the start. */
	void SimulateTimeBeforeStart(const FNetDemoNetworkMoveData& Move);

	/** Server: hands the request to the ability system, before the move is simulated, so that its root motion acts in this move. */
	void StartRequestedAbility(const FNetDemoNetworkMoveData& Move);

	/**
	 * Server: when a dash was requested too late for the engine's own step, simulates the missed part of it, up to a limit, and
	 * sets its clock to the client's, so that both end together.
	 */
	void CatchUpWithClient(FRootMotionSource& Source, float StartTimeStamp, float MoveTimeStamp);

	/** Server: how much time the engine itself will simulate for a move that arrives now. */
	float GetEngineStep(float MoveTimeStamp) const;

	/** Server: how many seconds of this dash may be simulated at once. */
	float GetCatchUpLimit(const FRootMotionSource& Source) const;

	/** Server: State.Sprinting follows what the character really does, so stamina effects do not depend on any ability RPC. */
	void PublishSprintTag();

	UAbilitySystemComponent* GetAbilitySystem() const;

	/** Ground speed while sprinting, as a multiple of the MoveSpeed attribute. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities", meta = (ClampMin = "1.0"))
	float SprintSpeedMultiplier = 1.6f;

	/**
	 * How many seconds of a movement ability the server simulates at once when the request comes late, after a lost connection.
	 * More is kinder to the player with the bad connection, less to everybody who sees the character jump.
	 * The engine's own step already covers 0.22 s. Console variable netdemo.MaxAbilityCatchUpTime overrides it.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities", meta = (ClampMin = "0.22", Units = "s"))
	float MaxAbilityCatchUpTime = 1.f;

	/** While the owner's ability system has any of these tags the character cannot move or jump. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities")
	FGameplayTagContainer MovementBlockedTags;

	/** While the owner's ability system has any of these tags a sprint request is not granted. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities")
	FGameplayTagContainer SprintBlockedTags;

	/** The sprint request of the move being simulated: player input on the owning client, the move's flag on the server. */
	uint8 bWantsToSprint : 1 = false;

	/** Server: whether State.Sprinting is currently set on the ability system. */
	uint8 bSprintTagPublished : 1 = false;

	/** Whether a Root Motion Source was moving the character at the last movement update. */
	uint8 bRootMotionWasActive : 1 = false;

	/** Owning client: a correction has arrived and its replay has not happened yet. */
	uint8 bCorrectionPending : 1 = false;

	/** Pending correction: where the character stood when it arrived. */
	FVector LocationBeforeCorrection = FVector::ZeroVector;

	/** Pending correction: how far client and server were apart in the corrected move. */
	float PendingCorrectionError = 0.f;

	/** Pending correction: the time stamp of the corrected move. */
	float PendingCorrectionTimeStamp = 0.f;

	/** Owning client: the request every new move takes along, until the server answers a move that carried it. */
	FNetDemoMoveAbilityRequest UnansweredAbilityRequest;

	/** Owning client: world time after which packets stop repeating moves even without an answer. Zero: not repeating. */
	double RepeatMovesUntilSeconds = 0.0;

	/** Server: the time stamp of the last move accepted from the client. The engine's own record also takes rejected moves. */
	float LastAcceptedMoveTimeStamp = 0.f;

	/** Server: world time when that move arrived. */
	double LastAcceptedMoveSeconds = 0.0;

	/** The moves of the packet being written on the owning client or read on the server. */
	FNetDemoNetworkMoveDataContainer PacketMoves;

	mutable TWeakObjectPtr<UAbilitySystemComponent> CachedAbilitySystem;
};
