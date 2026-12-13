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
 * Stopwatch of the dash: records when the key was pressed and when the dash movement began on the pressing client, on the
 * server and on another client, and joins the marks of one dash into one record.
 * One instance per game world, so every machine has its own. A client's instance takes its marks and sends them to the
 * server through ANetDemoMeasurementRelay. The server's instance adds its own mark, waits for the reports, writes the
 * record to the log and sends it to every client, where the HUD shows it.
 * It only listens to events of the ability system and the movement component; neither knows it exists.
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

	/** Server: marks that a client reported through its relay. */
	void ReceiveOwnerMarks(ACharacter& Character, const FGameplayTag& InputTag, double PressSeconds, double MovementSeconds);
	void ReceiveObserverMark(ACharacter& Character, double MovementSeconds);

	/** Client: a finished record that the server sent. */
	void AddFinishedRecord(const FNetDemoStopwatchRecord& Record);

	/** Client: the last finished records, oldest first. */
	const TArray<FNetDemoStopwatchRecord>& GetRecentRecords() const { return RecentRecords; }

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
	void HandleRootMotionActiveChanged(const UNetDemoCharacterMovementComponent& Movement, bool bActive);
	void HandlePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer);
	void HandleLogout(AGameModeBase* GameMode, AController* Exiting);

	/** Server: the open record of this character that a mark taken at MarkSeconds belongs to; opens one if there is none. */
	FNetDemoStopwatchRecord& FindOrAddOpenRecord(ACharacter& Character, double MarkSeconds);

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
	FDelegateHandle PostLoginHandle;
	FDelegateHandle LogoutHandle;
};
