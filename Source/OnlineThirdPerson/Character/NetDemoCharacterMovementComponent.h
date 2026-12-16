#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "GameplayAbilitySpecHandle.h"
#include "GameplayPrediction.h"
#include "GameplayTagContainer.h"
#include "NetDemoCharacterMovementComponent.generated.h"

class UAbilitySystemComponent;

/**
 * An ability activation request that travels inside a character move. It holds what the activation RPC of GAS holds:
 * which ability, the client's prediction key, and one number of client data. Movement only carries these three; what
 * they mean is the ability system's business. Movement itself adds the moment the ability started.
 */
struct FNetDemoMoveAbilityRequest
{
	FGameplayAbilitySpecHandle AbilityHandle;
	FPredictionKey PredictionKey;
	float EventMagnitude = 0.f;

	/** The client's movement clock (the time stamps of its moves) when the ability started. */
	float StartTimeStamp = 0.f;

	bool IsValid() const { return PredictionKey.IsValidKey(); }
};

/**
 * Ties character moves to the ability system: speed and the permission to move come from attributes and state tags,
 * the wish to sprint travels as a flag inside every move, an ability activation request can travel inside a move, and
 * the server reports actual sprinting back as a tag.
 * Simulates on the owning client (prediction) and on the server (authority); other clients only read speed from it.
 * It also announces, to whoever listens, when root motion starts, when the character leaves the ground and when
 * the server corrects its position.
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
	 * JumpDistance is how far the character then stands from where it stood before. ErrorDistance is how far apart client
	 * and server were in the corrected move: the mistake the jump makes up for, so a longer jump is the replay's own fault.
	 * SecondsSinceMove is how long ago the client made that move: the answer is late by the ping.
	 */
	DECLARE_MULTICAST_DELEGATE_FourParams(FOnPositionCorrected, const UNetDemoCharacterMovementComponent& /*Movement*/, float /*JumpDistance*/,
		float /*ErrorDistance*/, float /*SecondsSinceMove*/);
	static FOnPositionCorrected OnPositionCorrected;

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
	 * answers a move that carried it, so a lost packet delays the request only until the next move is sent, about a frame.
	 */
	void SendAbilityRequestInMoves(const FNetDemoMoveAbilityRequest& Request);

	/**
	 * Owning client only: called by the engine to send a move (ServerMovePacked, unreliable). While a movement that came with
	 * an ability request lasts, and until the server has answered its last move, the packet also repeats the last few moves,
	 * so the next packet that arrives brings the lost moves as well. Losing more moves in a row than a packet repeats (8)
	 * still makes the server cover the gap with one long step, as it does in plain walking.
	 */
	virtual void CallServerMovePacked(const FSavedMove_Character* NewMove, const FSavedMove_Character* PendingMove, const FSavedMove_Character* OldMove) override;

	/**
	 * Server only: called by the engine for each packet of moves. Simulates the repeated moves that were lost the first
	 * time and skips the ones it already has, then lets the engine simulate the new ones.
	 */
	virtual void ServerMove_HandleMoveData(const FCharacterNetworkMoveDataContainer& PacketMoves) override;

	/**
	 * Server only: fired for every move from the owning client that carries a request, right before the server
	 * simulates that move. One request arrives many times; telling the copies apart is the listener's job.
	 */
	DECLARE_DELEGATE_OneParam(FOnAbilityRequestReceived, const FNetDemoMoveAbilityRequest& /*Request*/);
	FOnAbilityRequestReceived OnAbilityRequestReceived;

	/**
	 * Server only: called for each move read out of a packet from the owning client, by the engine for its own and by
	 * ServerMove_HandleMoveData for the repeated ones. Hands the move's ability request over, then lets the engine simulate the move. A lost packet simply never
	 * gets here; the request comes with the next one, whose time step also covers the lost moves. If the ability started
	 * somewhere inside that step, the step is cut there, so the server starts the ability when the client did.
	 */
	virtual void ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData) override;

	/**
	 * Owning client only: the server's answer to a move, an acknowledgement or a correction (unreliable). Stops the
	 * repeating of the request once the answered move is one that carried it. If the answer is lost, the request
	 * keeps travelling until a later answer arrives.
	 */
	virtual void ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse) override;

	/**
	 * True while the sprint request of the current move is granted by this machine's tags.
	 * For one move the request is the same on client and server; the tags are not. They reach the client by replication,
	 * so after the server forbids sprinting (exhaustion, stun) the client predicts the old speed for about one round
	 * trip and is then corrected.
	 */
	bool IsSprinting() const;

	/** True while the ability system has one of MovementBlockedTags. */
	bool IsMovementBlocked() const;

	virtual float GetMaxSpeed() const override;
	virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;

protected:
	using Super::OnClientCorrectionReceived;
	using Super::ServerMoveHandleClientError;

	/**
	 * Server only: compares the client's position after a move with the server's and prepares the answer, which the engine
	 * sends at the end of the frame. Makes sure that of several moves in one frame the last one is answered.
	 */
	virtual void ServerMoveHandleClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel, const FVector& RelativeClientLocation,
		FMovementBaseInterfaceData* ClientMovementBaseInterfaceData, FName ClientBaseBoneName, uint8 ClientMovementMode) override;

	/** Simulates one received move on the server, or one replayed move on the owning client. The server also finishes root motion here. */
	virtual void MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags, const FVector& NewAccel) override;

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

	/** Owning client: whether the packet about to be sent should repeat recent moves. See CallServerMovePacked. */
	bool ShouldRepeatMoves();

	/**
	 * Server only: brings root motion that an ability has just started up to the client's, when the request came too late for
	 * the engine's step to cover the time since the client started it. The source's clock is set to the client's, so both end
	 * together; the way is made up for at most MaxAbilityCatchUpTime.
	 */
	void CatchUpWithClient(FRootMotionSource& Source, float StartTimeStamp, float MoveTimeStamp);

	/** Server only: removes root motion that has run out and applies its finish velocity, without waiting for the next move. */
	void RemoveFinishedRootMotion(float DeltaTime);

	/** Ground speed while sprinting, as a multiple of the MoveSpeed attribute. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities", meta = (ClampMin = "1.0"))
	float SprintSpeedMultiplier = 1.6f;

	/**
	 * How much of a movement ability's way the server makes up for at once when the request comes late, after a lost
	 * connection. More is kinder to the player with the bad connection, less to everybody who sees the character jump.
	 * The engine's own step already covers 0.22 s. Console variable netdemo.MaxAbilityCatchUpTime overrides it.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities", meta = (ClampMin = "0.22", Units = "s"))
	float MaxAbilityCatchUpTime = 0.5f;

	/** While the owner's ability system has any of these tags the character cannot move or jump. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities")
	FGameplayTagContainer MovementBlockedTags;

	/** While the owner's ability system has any of these tags a sprint request is not granted. */
	UPROPERTY(EditDefaultsOnly, Category = "Character Movement: Abilities")
	FGameplayTagContainer SprintBlockedTags;

	/** The sprint request of the move being simulated: player input on the owning client, the move's flag on the server. */
	uint8 bWantsToSprint : 1 = false;

	/** Owning client: the request every new move takes along, until the server answers a move that carried it. */
	FNetDemoMoveAbilityRequest UnconfirmedAbilityRequest;

	/** Owning client: world time after which packets stop repeating moves even if the server has not answered. Zero: not repeating. */
	double RepeatMovesUntilSeconds = 0.0;

	/** Storage for moves on their way to the server and back out of a packet; makes every move able to hold a request. */
	TUniquePtr<FCharacterNetworkMoveDataContainer> MoveDataContainer;

	/** Server only: whether State.Sprinting is currently set on the ability system. */
	uint8 bSprintTagPublished : 1 = false;

	/** Whether a Root Motion Source was moving the character at the last movement update. */
	uint8 bRootMotionWasActive : 1 = false;

	/** Owning client: a correction has arrived and its replay has not happened yet. */
	uint8 bCorrectionPending : 1 = false;

	/** Owning client: where the character stood when the pending correction arrived. */
	FVector LocationBeforeCorrection = FVector::ZeroVector;

	/** Owning client: how far client and server were apart in the corrected move. */
	float PendingCorrectionError = 0.f;

	/** Owning client: the time stamp of the corrected move. */
	float PendingCorrectionTimeStamp = 0.f;

	mutable TWeakObjectPtr<UAbilitySystemComponent> CachedAbilitySystem;
};
