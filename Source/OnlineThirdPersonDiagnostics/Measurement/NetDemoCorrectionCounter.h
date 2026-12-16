#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "NetDemoCorrectionCounter.generated.h"

class UNetDemoCharacterMovementComponent;

/**
 * Counts the position corrections that the server sent to the local player's character in the last seconds, and writes
 * each one to the log with the distance the character jumped on screen. Corrections that arrive in the same frame
 * make one jump and are counted once.
 * One instance per game world; only a client's instance ever hears about a correction, because the server corrects
 * nobody but owning clients. It only listens to the movement component, which does not know it exists.
 */
UCLASS()
class UNetDemoCorrectionCounter : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** The length of the "recent" window. */
	static constexpr double WindowSeconds = 10.0;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** How many corrections arrived during the last WindowSeconds. */
	int32 GetRecentCount() const;

	/** The longest jump (cm) among them. Many corrections move nothing: the replay ends where the character already stood. */
	float GetRecentLargestJump() const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void HandlePositionCorrected(const UNetDemoCharacterMovementComponent& Movement, float JumpDistance,
		float ErrorDistance, float SecondsSinceMove);

	struct FCorrection
	{
		/** Clock time (FPlatformTime::Seconds) of the correction. */
		double Seconds = 0.0;
		float JumpDistance = 0.f;
	};

	/** The corrections inside the window, oldest first. */
	TArray<FCorrection> Corrections;

	FDelegateHandle PositionCorrectedHandle;
};
