#pragma once

#include "GameplayTagContainer.h"
#include "Measurement/NetDemoStopwatchRecord.h"
#include "Subsystems/WorldSubsystem.h"
#include "NetDemoStopwatch.generated.h"

class ACharacter;
class AController;
class AGameModeBase;
class ANetDemoMeasurementRelay;
class APlayerController;
class UNetDemoAbilitySystemComponent;
class UNetDemoCharacterMovementComponent;

/**
 * Stopwatch of a movement (a dash, a jump): joins the key press and the starts of the movement on the pressing client,
 * the server and another client into one record. One instance per game world. A client's instance takes its marks and
 * sends them to the server through ANetDemoMeasurementRelay; the server's instance adds its own mark, logs the record
 * and sends it back to every client for the HUD. It only listens to events of the ability system and the movement
 * component. Players get their relay when they log in, so a seamless travel would leave them without one.
 */
UCLASS()
class UNetDemoStopwatch : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Client: the relay that leads to the server, or null when it is gone. Called by the relay itself. */
	void SetLocalRelay(ANetDemoMeasurementRelay* Relay);

	/**
	 * Server: marks that a client reported through its relay. They are a client's word: a time far from the server's
	 * clock is ignored, and no client can make the server keep more than a few records per character.
	 */
	void ReceiveOwnerMarks(ACharacter& Character, ENetDemoTimedMovement Movement, const FGameplayTag& InputTag,
		double PressSeconds, double MovementSeconds);
	void ReceiveObserverMark(ACharacter& Character, ENetDemoTimedMovement Movement, double MovementSeconds);

	/** Client: a finished record that the server sent. */
	void AddFinishedRecord(const FNetDemoStopwatchRecord& Record);

	/** Client: the finished record of what this player pressed at this moment, or null if it has not come or is long past. */
	const FNetDemoStopwatchRecord* FindRecord(int32 PlayerId, double PressSeconds) const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Server: a record still waiting for the reports of the clients. */
	struct FOpenRecord
	{
		int32 Id = 0;
		TWeakObjectPtr<ACharacter> Character;
		FNetDemoStopwatchRecord Record;
	};

	void HandleAbilityActivatedByInput(const UNetDemoAbilitySystemComponent& AbilitySystem, const FGameplayTag& InputTag);
	void HandleRootMotionStarted(const UNetDemoCharacterMovementComponent& MovementComponent);
	void HandleLeftGround(const UNetDemoCharacterMovementComponent& MovementComponent);
	void HandlePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer);
	void HandleLogout(AGameModeBase* GameMode, AController* Exiting);

	/** Any machine: takes this machine's mark for a movement that has just begun and passes it on. */
	void MarkMovementStart(const UNetDemoCharacterMovementComponent& MovementComponent, ENetDemoTimedMovement Movement);

	/** Server: the open record of this character and movement that a mark taken at MarkSeconds belongs to, or null. */
	FNetDemoStopwatchRecord* FindOpenRecord(const ACharacter& Character, ENetDemoTimedMovement Movement, double MarkSeconds);

	/** Server: the same, and opens a record when there is none. Null only when AddOpenRecord refuses. */
	FNetDemoStopwatchRecord* FindOrAddOpenRecord(ACharacter& Character, ENetDemoTimedMovement Movement, double MarkSeconds);

	/** Server: opens a record; null when the character already has as many records as allowed. */
	FNetDemoStopwatchRecord* AddOpenRecord(ACharacter& Character, ENetDemoTimedMovement Movement);

	/** Server: stops waiting for reports, logs the record and sends it to every client. */
	void FinishRecord(int32 RecordId);

	TArray<FOpenRecord> OpenRecords;
	int32 NextRecordId = 0;

	TWeakObjectPtr<ANetDemoMeasurementRelay> LocalRelay;
	FGameplayTag LastPressTag;
	double LastPressSeconds = 0.0;
	TArray<FNetDemoStopwatchRecord> RecentRecords;

	FDelegateHandle AbilityActivatedHandle;
	FDelegateHandle RootMotionHandle;
	FDelegateHandle LeftGroundHandle;
	FDelegateHandle PostLoginHandle;
	FDelegateHandle LogoutHandle;
};
