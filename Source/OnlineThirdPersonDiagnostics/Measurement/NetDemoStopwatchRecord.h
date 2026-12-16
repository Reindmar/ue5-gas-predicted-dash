#pragma once

#include "GameplayTagContainer.h"
#include "NetDemoStopwatchRecord.generated.h"

/** The movements the stopwatch times; the names appear in the log. */
namespace NetDemoStopwatchMovement
{
	/** A Root Motion Source began to move the character: in this project, a dash. */
	inline const FName RootMotion(TEXT("RootMotion"));

	/** The character left the ground: a jump, or a step off an edge. */
	inline const FName LeftGround(TEXT("LeftGround"));
}

/**
 * One finished stopwatch record: the moment a key was pressed and the moments the movement it caused began on the pressing
 * client, on the server and on another client.
 * Times are seconds of the PC's clock (FPlatformTime::Seconds). They can be compared only because the demo runs the
 * server and all clients on one PC. Zero means that machine never reported the mark.
 */
USTRUCT()
struct FNetDemoStopwatchRecord
{
	GENERATED_BODY()

	/** APlayerState::GetPlayerId of the player whose character moved. */
	UPROPERTY()
	int32 PlayerId = INDEX_NONE;

	/** One of NetDemoStopwatchMovement. */
	UPROPERTY()
	FName Movement;

	/** The ability input that was pressed. Empty for a movement no ability starts, or when the presser's report is missing. */
	UPROPERTY()
	FGameplayTag InputTag;

	UPROPERTY()
	double PressSeconds = 0.0;

	UPROPERTY()
	double OwnerSeconds = 0.0;

	UPROPERTY()
	double ServerSeconds = 0.0;

	UPROPERTY()
	double ObserverSeconds = 0.0;

	/** The moment the other marks are measured from: the key press, or the earliest mark when the press is unknown. */
	double GetStartSeconds() const
	{
		if (PressSeconds > 0.0)
		{
			return PressSeconds;
		}

		double Start = TNumericLimits<double>::Max();
		for (const double Mark : { OwnerSeconds, ServerSeconds, ObserverSeconds })
		{
			if (Mark > 0.0)
			{
				Start = FMath::Min(Start, Mark);
			}
		}
		return Start;
	}

	/** "+172.4 ms" for a mark, or "none" when it is missing. */
	FString DescribeMark(double MarkSeconds) const
	{
		return MarkSeconds > 0.0 ? FString::Printf(TEXT("%+.1f ms"), (MarkSeconds - GetStartSeconds()) * 1000.0) : FString(TEXT("none"));
	}
};
