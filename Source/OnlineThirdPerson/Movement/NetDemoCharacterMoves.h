#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/CharacterMovementReplication.h"
#include "GameplayAbilitySpecHandle.h"
#include "GameplayPrediction.h"

/**
 * How one move of the character looks on its way from the owning client to the server. The engine lets a project add its
 * own data to a move by replacing three types, and this file holds them in the order the data travels:
 *   FNetDemoSavedMove                  the client remembers a move until the server has answered it;
 *   FNetDemoNetworkMoveData            the same move as it is written into a packet and read out of it;
 *   FNetDemoNetworkMoveDataContainer   all the moves of one packet.
 * What is added to a move: the wish to sprint and an ability activation request. What is added to a packet: repeated moves.
 */

/**
 * An ability activation request that travels inside a move. It holds what the activation RPC of GAS holds: which ability,
 * the client's prediction key, and one number of client data. Movement only carries these three; what they mean is the
 * ability system's business. Movement itself adds the moment the ability started.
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

/** A move that the owning client has made and keeps until the server has answered it. */
class FNetDemoSavedMove final : public FSavedMove_Character
{
public:
	virtual void Clear() override;
	virtual void SetMoveFor(ACharacter* Character, float InDeltaTime, FVector const& NewAccel,
		FNetworkPredictionData_Client_Character& ClientData) override;

	/**
	 * The engine sends these flags with every move and never combines moves whose flags differ, so a change of sprint always
	 * starts a new move. The second flag tells FNetDemoNetworkMoveData that a request follows in the packet.
	 */
	virtual uint8 GetCompressedFlags() const override;
	static constexpr uint8 SprintFlag = FLAG_Custom_0;
	static constexpr uint8 AbilityRequestFlag = FLAG_Custom_1;

	/** Called before each replayed move. See NetDemoCorrections::EndEarlierRootMotion. */
	virtual void PrepMoveFor(ACharacter* Character) override;

	FNetDemoMoveAbilityRequest AbilityRequest;

private:
	uint8 bWantsToSprint : 1 = false;
};

/** One move inside a packet: the engine's fields plus the ability request, when the move has one. */
struct FNetDemoNetworkMoveData final : public FCharacterNetworkMoveData
{
	virtual void ClientFillNetworkMoveData(const FSavedMove_Character& ClientMove, ENetworkMoveType MoveType) override;
	virtual bool Serialize(UCharacterMovementComponent& CharacterMovement, FArchive& Ar, UPackageMap* PackageMap,
		ENetworkMoveType MoveType) override;

	FNetDemoMoveAbilityRequest AbilityRequest;
};

/**
 * The moves of one packet: the engine's three (the new one, one the client held back, an old important one) and the
 * repeated ones. The movement component owns one container: the owning client fills it before a packet is written, the
 * server reads every incoming packet into it.
 */
struct FNetDemoNetworkMoveDataContainer final : public FCharacterNetworkMoveDataContainer
{
	FNetDemoNetworkMoveDataContainer();

	virtual bool Serialize(UCharacterMovementComponent& CharacterMovement, FArchive& Ar, UPackageMap* PackageMap) override;

	/** Puts the last unanswered moves into the packet again, leaving out the two that it carries anyway. Owning client. */
	void FillRepeatedMoves(const TArray<FSavedMovePtr>& UnansweredMoves, const FSavedMove_Character* NewMove,
		const FSavedMove_Character* PendingMove);

	/** About 80 ms of moves at 100 frames per second: longer than the 50 ms bursts of loss the project measures. */
	static constexpr int32 MaxRepeatedMoves = 8;

	/** Moves made right before the others in the packet, oldest first. */
	TArray<FNetDemoNetworkMoveData, TInlineAllocator<MaxRepeatedMoves>> RepeatedMoves;

private:
	FNetDemoNetworkMoveData MoveData[3];
};

/** Owning client: makes the engine allocate FNetDemoSavedMove instead of its own saved move, and keep more of them. */
class FNetDemoNetworkPredictionData_Client final : public FNetworkPredictionData_Client_Character
{
public:
	explicit FNetDemoNetworkPredictionData_Client(const UCharacterMovementComponent& ClientMovement);

	virtual FSavedMovePtr AllocateNewMove() override { return FSavedMovePtr(new FNetDemoSavedMove()); }
};
