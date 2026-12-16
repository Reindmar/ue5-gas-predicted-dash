#include "Measurement/NetDemoDashHistory.h"

#include "AbilitySystem/NetDemoAbilitySystemComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Measurement/NetDemoCorrectionHistory.h"
#include "Movement/NetDemoCharacterMovementComponent.h"
#include "NetDemoMode.h"

namespace
{
	/** A key press counts as the cause of a dash that begins within this time. */
	constexpr double PressToMovementSeconds = 0.5;

	/** After its end a dash still slides to a stop. Tools/pie_driver.py uses the same time (DASH_WINDOW_TAIL_SECONDS). */
	constexpr double TailSeconds = 0.3;
}

void UNetDemoDashHistory::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	AbilityActivatedHandle = UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput.AddUObject(this,
		&UNetDemoDashHistory::HandleAbilityActivatedByInput);
	RootMotionHandle = UNetDemoCharacterMovementComponent::OnRootMotionStarted.AddUObject(this,
		&UNetDemoDashHistory::HandleRootMotionStarted);
}

void UNetDemoDashHistory::Deinitialize()
{
	UNetDemoAbilitySystemComponent::OnAbilityActivatedByInput.Remove(AbilityActivatedHandle);
	UNetDemoCharacterMovementComponent::OnRootMotionStarted.Remove(RootMotionHandle);

	Super::Deinitialize();
}

bool UNetDemoDashHistory::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TArray<FNetDemoCorrection> UNetDemoDashHistory::FindCorrections(const FNetDemoDash& Dash) const
{
	const double EndSeconds = Dash.PressSeconds + Dash.DurationSeconds + TailSeconds;
	return GetWorld()->GetSubsystem<UNetDemoCorrectionHistory>()->GetCorrections().FilterByPredicate(
		[&Dash, EndSeconds](const FNetDemoCorrection& Correction)
		{
			return !Correction.bCausedByTeleport && Correction.MoveSeconds >= Dash.PressSeconds && Correction.MoveSeconds <= EndSeconds;
		});
}

FNetDemoDashTally UNetDemoDashHistory::CountDashes(bool bAfter) const
{
	FNetDemoDashTally Tally;
	for (const FNetDemoDash& Dash : Dashes)
	{
		if (Dash.bAfter == bAfter)
		{
			++Tally.NumDashes;
			Tally.NumPulledBack += FindCorrections(Dash).IsEmpty() ? 0 : 1;
		}
	}
	return Tally;
}

void UNetDemoDashHistory::HandleAbilityActivatedByInput(const UNetDemoAbilitySystemComponent& AbilitySystem,
	const FGameplayTag& InputTag)
{
	// The events are static, and Play In Editor keeps several worlds in one process: take only this world's.
	if (AbilitySystem.GetWorld() == GetWorld())
	{
		LastPress.PressSeconds = FPlatformTime::Seconds();
		LastPress.bAfter = NetDemoMode::IsAfter();
	}
}

void UNetDemoDashHistory::HandleRootMotionStarted(const UNetDemoCharacterMovementComponent& Movement)
{
	const ACharacter* Character = Movement.GetCharacterOwner();
	const bool bMine = Movement.GetWorld() == GetWorld() && Character && Character->IsLocallyControlled();
	if (!bMine || FPlatformTime::Seconds() - LastPress.PressSeconds > PressToMovementSeconds)
	{
		return;
	}

	for (const TSharedPtr<FRootMotionSource>& Source : Movement.CurrentRootMotion.RootMotionSources)
	{
		LastPress.DurationSeconds = FMath::Max(0.f, Source->GetDuration());
	}
	Dashes.Add(LastPress);

	// One press makes one dash, even if a correction starts its root motion again.
	LastPress = FNetDemoDash();
}
