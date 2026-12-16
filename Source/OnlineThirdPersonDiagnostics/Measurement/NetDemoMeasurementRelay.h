#pragma once

#include "GameFramework/Info.h"
#include "GameplayTagContainer.h"
#include "Measurement/NetDemoStopwatchRecord.h"
#include "NetDemoMeasurementRelay.generated.h"

class ACharacter;

/**
 * Carries what the measurements have to tell each other between one client and the server.
 * The server spawns one per player and makes that player's controller its owner: only then may the client call the
 * Server functions, and only that client receives the Client functions. It keeps no data; both ends hand everything
 * to UNetDemoStopwatch and UNetDemoCorrectionHistory. Nothing in the game refers to it.
 */
UCLASS(NotPlaceable)
class ANetDemoMeasurementRelay : public AInfo
{
	GENERATED_BODY()

public:
	ANetDemoMeasurementRelay();

	/**
	 * Owning client -> server: when the local player pressed the input and when its own character began to move.
	 * Reliable: a lost packet delays the report but never drops it, and the marks inside are clock times, so a late
	 * report measures the same as a prompt one.
	 */
	UFUNCTION(Server, Reliable)
	void ServerReportOwnerMarks(ENetDemoTimedMovement Movement, FGameplayTag InputTag, double PressSeconds,
		double MovementSeconds);

	/** Owning client -> server: when this client saw another player's character begin to move. Reliable, as above. */
	UFUNCTION(Server, Reliable)
	void ServerReportObserverMark(ACharacter* Character, ENetDemoTimedMovement Movement, double MovementSeconds);

	/** Server -> owning client: a finished record to show. Reliable: every record reaches every screen. */
	UFUNCTION(Client, Reliable)
	void ClientShowRecord(const FNetDemoStopwatchRecord& Record);

	/**
	 * Server -> owning client: something has teleported your character after your move with this time stamp. Reliable: if it
	 * comes after the correction it explains, that correction is explained later.
	 */
	UFUNCTION(Client, Reliable)
	void ClientReportTeleport(float MoveTimeStamp);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
