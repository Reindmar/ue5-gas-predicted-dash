#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "NetDemoCorrectionHistory.generated.h"

class UNetDemoCharacterMovementComponent;

/** One position correction that moved the local player's character. Times are seconds of the PC's clock. */
struct FNetDemoCorrection
{
	double ArrivalSeconds = 0.0;

	/** When the client had made the move that the server corrected: earlier than the arrival by the ping. */
	double MoveSeconds = 0.0;

	/** The same two moments on the clock of the client's moves, which the server knows as well. */
	float ArrivalTimeStamp = 0.f;
	float MoveTimeStamp = 0.f;

	/** How far the character jumped on screen, cm. */
	float JumpDistance = 0.f;

	/** The server had put the character somewhere else on purpose, so nothing was predicted wrong. */
	bool bCausedByTeleport = false;
};

/**
 * Remembers the position corrections that moved the local player's character since the session began, and writes every
 * correction to the log. Corrections that arrive in the same frame make one jump and are one entry.
 * One instance per game world; only a client's instance ever hears about a correction, because the server corrects
 * nobody but owning clients. It only listens to the movement component, which does not know it exists.
 */
UCLASS()
class UNetDemoCorrectionHistory : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Oldest first. Those that moved the character by less than VisibleJump are left out: nobody can see them. */
	const TArray<FNetDemoCorrection>& GetCorrections() const { return Corrections; }

	/**
	 * Client, called by the relay: the server has teleported this client's character after simulating its moves up to
	 * MoveTimeStamp. May arrive after the correction it explains.
	 */
	void AddTeleport(float MoveTimeStamp);

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Half a centimetre. Tools/pie_driver.py uses the same limit (MOVED_CM). */
	static constexpr float VisibleJump = 0.5f;

	void HandlePositionCorrected(const UNetDemoCharacterMovementComponent& Movement, float JumpDistance,
		float ErrorDistance, float SecondsSinceMove);

	/** Marks the corrections that a teleport explains. */
	void ExplainByTeleports();

	TArray<FNetDemoCorrection> Corrections;

	/** The teleports whose correction has not arrived yet, as time stamps of moves. */
	TArray<float> UnexplainedTeleports;

	FDelegateHandle PositionCorrectedHandle;
};
