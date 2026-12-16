#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "NetDemoDashHistory.generated.h"

class UNetDemoAbilitySystemComponent;
class UNetDemoCharacterMovementComponent;
struct FGameplayTag;
struct FNetDemoCorrection;

/** One dash of the local player. Times are seconds of the PC's clock. */
struct FNetDemoDash
{
	double PressSeconds = 0.0;
	float DurationSeconds = 0.f;

	/** Which of the two dashes it was: the mode at the key press (NetDemoMode). */
	bool bAfter = false;
};

/** How the dashes of one mode went. */
struct FNetDemoDashTally
{
	int32 NumDashes = 0;
	int32 NumPulledBack = 0;
};

/**
 * Remembers the dashes the local player has made since the session began and says which of them the server corrected.
 * One instance per game world; only a client's instance has dashes in it. It only listens to events of the ability system
 * and the movement component.
 */
UCLASS()
class UNetDemoDashHistory : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Oldest first. */
	const TArray<FNetDemoDash>& GetDashes() const { return Dashes; }

	/**
	 * The corrections that moved the character and belong to this dash: the corrected move was made between the key press and
	 * a moment after the end of the dash. The arrival does not count, it is later by the ping.
	 */
	TArray<FNetDemoCorrection> FindCorrections(const FNetDemoDash& Dash) const;

	FNetDemoDashTally CountDashes(bool bAfter) const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void HandleAbilityActivatedByInput(const UNetDemoAbilitySystemComponent& AbilitySystem, const FGameplayTag& InputTag);
	void HandleRootMotionStarted(const UNetDemoCharacterMovementComponent& Movement);

	TArray<FNetDemoDash> Dashes;

	/** The last ability key press. It becomes a dash when root motion starts to move the character. */
	FNetDemoDash LastPress;

	FDelegateHandle AbilityActivatedHandle;
	FDelegateHandle RootMotionHandle;
};
