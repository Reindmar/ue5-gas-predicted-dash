#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "NetDemoFilmingLibrary.generated.h"

/** What Tools/pie_measurements.py needs to film the game and the engine does not offer to scripts. */
UCLASS()
class UNetDemoFilmingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Spawns an actor in a running game, on this machine only. The editor's own spawning functions would put it into the map. */
	UFUNCTION(BlueprintCallable, Category = "Filming", meta = (WorldContext = "WorldContextObject"))
	static AActor* SpawnForFilming(const UObject* WorldContextObject, TSubclassOf<AActor> ActorClass, const FTransform& Transform);
};
