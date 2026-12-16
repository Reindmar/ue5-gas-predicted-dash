#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "NetDemoTeleportWatch.generated.h"

class AGameModeBase;
class APawn;
class APlayerController;
class USceneComponent;
enum class ETeleportType : uint8;
enum class EUpdateTransformFlags : int32;

/**
 * Server: notices when something other than movement puts a player's character elsewhere, and tells that player's client
 * through ANetDemoMeasurementRelay. The client learns its new place from a correction, which is not a mistake of prediction.
 * One instance per game world; on clients it does nothing.
 */
UCLASS()
class UNetDemoTeleportWatch : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void HandlePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer);

	UFUNCTION()
	void HandlePossessedPawnChanged(APawn* OldPawn, APawn* NewPawn);

	void HandleTransformUpdated(USceneComponent* Root, EUpdateTransformFlags Flags, ETeleportType Teleport);

	FDelegateHandle PostLoginHandle;
};
