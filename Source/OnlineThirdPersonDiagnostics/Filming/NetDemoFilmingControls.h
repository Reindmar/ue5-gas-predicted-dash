#pragma once

#include "Components/ActorComponent.h"
#include "NetDemoFilmingControls.generated.h"

class UInputAction;
class UInputMappingContext;

/** The networks the keys switch between. The numbers are those of the automatic tests, with some jitter in the delay. */
enum class ENetDemoNetworkPreset : uint8
{
	/** No emulation. */
	Good,

	/** Late packets, and 10% of them lost at random. */
	RandomLoss,

	/** Late packets, and none at all for a moment twice a second. */
	LossBursts
};

/**
 * Keys for showing the project: switch between the two dashes, make the network bad, drop the connection.
 * Lives on the HUD of each client and listens to that client's keyboard. A network is set for all clients of the editor at
 * once, so that the other player's picture is late as well; outside the editor a client can only change its own.
 */
UCLASS()
class UNetDemoFilmingControls : public UActorComponent
{
	GENERATED_BODY()

public:
	ENetDemoNetworkPreset GetNetworkPreset() const { return NetworkPreset; }

protected:
	virtual void BeginPlay() override;

private:
	void ToggleMode();
	void UseGoodNetwork();
	void UseRandomLoss();
	void UseLossBursts();
	void DropConnection();

	/** Sets the network on every client this process can reach. */
	void SetNetworkForAllClients(ENetDemoNetworkPreset Preset) const;

	/** Sets the network of this client: how late its packets are and how many are lost, both ways. */
	void SetNetwork(ENetDemoNetworkPreset Preset);

	/** This client neither sends nor receives anything for this long. */
	void LoseEverything(int32 Milliseconds) const;

	UPROPERTY(EditDefaultsOnly, Category = "Filming")
	TObjectPtr<UInputMappingContext> InputMapping;

	UPROPERTY(EditDefaultsOnly, Category = "Filming")
	TObjectPtr<UInputAction> ToggleModeAction;

	UPROPERTY(EditDefaultsOnly, Category = "Filming")
	TObjectPtr<UInputAction> GoodNetworkAction;

	UPROPERTY(EditDefaultsOnly, Category = "Filming")
	TObjectPtr<UInputAction> RandomLossAction;

	UPROPERTY(EditDefaultsOnly, Category = "Filming")
	TObjectPtr<UInputAction> LossBurstsAction;

	UPROPERTY(EditDefaultsOnly, Category = "Filming")
	TObjectPtr<UInputAction> DropConnectionAction;

	ENetDemoNetworkPreset NetworkPreset = ENetDemoNetworkPreset::Good;
	FTimerHandle BurstTimer;
};
