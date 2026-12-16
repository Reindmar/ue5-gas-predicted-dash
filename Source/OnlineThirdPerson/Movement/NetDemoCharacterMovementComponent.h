#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "GameplayTagContainer.h"
#include "Movement/NetDemoCharacterMoves.h"
#include "NetDemoCharacterMovementComponent.generated.h"

class UAbilitySystemComponent;

/**
 * Ties character movement to the ability system. Speed and the permission to move come from attributes and state tags. The
 * wish to sprint and an ability activation request travel inside the moves. The server reports actual sprinting as a tag.
 * Simulates on the owning client (prediction) and on the server (authority); other clients only read speed from it.
 *
 * A dash over a bad network, in the order things happen:
 *   owning client   SendAbilityRequestInMoves    the dash has started here; every move now says so, and when;
 *                   CallServerMovePacked         every packet also repeats the last moves, in case they were lost;
 *   server          ForcePositionUpdate          while nothing arrives, the character walks on; remembers from where;
 *                   ServerMove_HandleMoveData    simulates the moves it has missed;
 *                   ServerMove_PerformMovement   starts the dash at the client's moment of the start;
 *                   GoBackToStart                after a longer silence, takes back the walking past that moment;
 *                   CatchUpWithClient            and simulates the missed part of the dash;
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
	DECLARE_MULTICAST_DELEGATE_FourParams(FOnPositionCorrected, const UNetDemoCharacterMovementComponent& /*Movement*/,
		float /*JumpDistance*/, float /*ErrorDistance*/, float /*SecondsSinceMove*/);
	static ONLINETHIRDPERSON_API FOnPositionCorrected OnPositionCorrected;

	/**
	 * Server only: fired for every move from the owning client that carries a request, right before the server
	 * simulates that move. One request arrives many times; telling the copies apart is the listener's job.
	 */
	DECLARE_DELEGATE_OneParam(FOnAbilityRequestReceived, const FNetDemoMoveAbilityRequest& /*Request*/);
	FOnAbilityRequestReceived OnAbilityRequestReceived;

	/**
	 * Owning client: says whether the player wants to sprint. Travels as a bit in every move (ServerMovePacked, unreliable): a
	 * lost packet does not lose it, and it cannot arrive earlier or later than the move it belongs to, as an RPC could.
	 */
	void SetSprintInput(bool bNewWantsToSprint);
	bool GetSprintInput() const { return bWantsToSprint; }

	/**
	 * Owning client, called by the ability system right after it has started an ability: attaches the request to every new move
	 * until the server answers one that carried it. A lost packet (ServerMovePacked, unreliable) delays it by about a frame.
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

	/**
	 * Server: called by the engine (APlayerController::TickActor) every 0.25 s while no moves arrive from the client, for at most
	 * a second. The character walks on with its last input, so going silent does not stop it.
	 */
	virtual bool ForcePositionUpdate(float DeltaTime) override;

protected:
	// The engine keeps older versions of these two functions under the same names.
	using Super::OnClientCorrectionReceived;
	using Super::ServerMoveHandleClientError;

	/**
	 * Owning client, called by the engine to send a move (unreliable). During a dash, and until the server has answered its
	 * last move, the packet also repeats the last MaxRepeatedMoves moves, so the next one to arrive brings the lost ones too.
	 */
	virtual void CallServerMovePacked(const FSavedMove_Character* NewMove, const FSavedMove_Character* PendingMove,
		const FSavedMove_Character* OldMove) override;

	/**
	 * Owning client: the server's answer to a move, an acknowledgement or a correction (unreliable). Detaches the request once a
	 * move that carried it is answered; if this answer is lost, a later one does it.
	 */
	virtual void ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse) override;

	/** Owning client: a correction has arrived. Notes where the character stands before the engine moves it. */
	virtual void OnClientCorrectionReceived(FNetworkPredictionData_Client_Character& ClientData, float TimeStamp,
		FVector NewLocation, FVector NewVelocity, FMovementBaseInterfaceData* NewMovementBaseInterfaceData,
		FName NewBaseBoneName, bool bHasBase, bool bBaseRelativePosition, uint8 ServerMovementMode,
		FVector ServerGravityDirection) override;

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

	/** Server: compares the client's position after a move with its own and prepares the answer, sent at the end of the frame. */
	virtual void ServerMoveHandleClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel,
		const FVector& RelativeClientLocation, FMovementBaseInterfaceData* ClientMovementBaseInterfaceData,
		FName ClientBaseBoneName, uint8 ClientMovementMode) override;

	/** Simulates one received move on the server, or one replayed move on the owning client. */
	virtual void MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags, const FVector& NewAccel) override;
	virtual void UpdateFromCompressedFlags(uint8 Flags) override;

	virtual void OnMovementUpdated(float DeltaSeconds, const FVector& OldLocation, const FVector& OldVelocity) override;
	virtual void OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode) override;

private:
	/**
	 * True while the sprint request of the current move is granted by this machine's tags. Tags reach the client by
	 * replication, so after the server forbids sprinting (exhaustion, stun) the client predicts the old speed for about one
	 * round trip and is then corrected.
	 */
	bool IsSprinting() const;

	/** True while the ability system has one of MovementBlockedTags. */
	bool IsMovementBlocked() const;

	/** Owning client: extends or ends the repeating of moves. Returns whether the packet about to be sent repeats them. */
	bool UpdateMoveRepeating();

	/** Server: when the requested ability started inside the step of this move, simulates the part of the step before the start. */
	void SimulateTimeBeforeStart(const FNetDemoNetworkMoveData& Move);

	/** Server: hands the request to the ability system, before the move is simulated, so that its root motion acts in this move. */
	void StartRequestedAbility(const FNetDemoNetworkMoveData& Move);

	/**
	 * Server: when the engine has walked the silent client's character past the start of the dash, puts it back and walks only
	 * up to the start. Otherwise that time would count twice, as walking and as dash.
	 */
	void GoBackToStart(FRootMotionSource& Source, float StartTimeStamp);

	/**
	 * Server: when a dash was requested too late for the engine's own step, simulates the missed part of it, up to a limit, and
	 * sets its clock to the client's, so that both end together.
	 */
	void CatchUpWithClient(FRootMotionSource& Source, float StartTimeStamp, float MoveTimeStamp);

	/** Server: moves the character on in short steps, as the engine makes them itself: it stops at walls and follows the ground. */
	void SimulateInSteps(float Seconds);

	/** Server: how much time the engine itself will simulate for a move that arrives now. */
	float GetEngineStep(float MoveTimeStamp) const;

	/** Server: how many seconds of a dash with this start may be simulated at once. */
	float GetCatchUpLimit(const FRootMotionSource& Source, float StartTimeStamp) const;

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

	struct FPendingCorrection
	{
		/** Where the character stood when the first correction of the frame arrived. */
		FVector LocationBefore = FVector::ZeroVector;

		/** How far client and server were apart in the corrected move. */
		float Error = 0.f;

		float MoveTimeStamp = 0.f;
	};

	/** Owning client: a correction that has arrived and whose replay has not happened yet. */
	TOptional<FPendingCorrection> PendingCorrection;

	/** Owning client: the request every new move takes along, until the server answers a move that carried it. */
	FNetDemoMoveAbilityRequest UnansweredAbilityRequest;

	/** Owning client: world time after which packets stop repeating moves even without an answer. Zero: not repeating. */
	double RepeatMovesUntilSeconds = 0.0;

	/** Server: the time stamp of the last move accepted from the client. The engine's own record also takes rejected moves. */
	float LastAcceptedMoveTimeStamp = 0.f;

	/** Server: world time when that move arrived. */
	double LastAcceptedMoveSeconds = 0.0;

	struct FForcedWalk
	{
		/** The client's clock, the place and the velocity from which the engine began to move the character on its own. */
		float StartTimeStamp = 0.f;
		FVector StartLocation = FVector::ZeroVector;
		FVector StartVelocity = FVector::ZeroVector;

		/** Where it has brought the character so far. */
		FVector EndLocation = FVector::ZeroVector;
	};

	/** Server: how the engine has moved the character on the ground since the last accepted move, while nothing arrived. */
	TOptional<FForcedWalk> ForcedWalk;

	/** The moves of the packet being written on the owning client or read on the server. */
	FNetDemoNetworkMoveDataContainer PacketMoves;

	mutable TWeakObjectPtr<UAbilitySystemComponent> CachedAbilitySystem;
};
