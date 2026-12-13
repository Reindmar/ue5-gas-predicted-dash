#pragma once

#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "NetDemoDeathComponent.generated.h"

/**
 * Turns the character's body into a corpse once its ability system has the State.Dead tag.
 * Lives on the character on every machine. The tag is its only input, so the same code reacts to the effect the server
 * applies and to the tag that reaches clients by replication. Nothing is undone: a dead character is destroyed and the
 * player gets a new one (UNetDemoAbility_Death).
 */
UCLASS()
class UNetDemoDeathComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UNetDemoDeathComponent();

protected:
	virtual void BeginPlay() override;

private:
	void OnDeadTagChanged(const FGameplayTag Tag, int32 NewCount);
};
