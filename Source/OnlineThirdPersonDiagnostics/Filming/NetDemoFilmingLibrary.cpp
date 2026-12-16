#include "Filming/NetDemoFilmingLibrary.h"

#include "Engine/World.h"

AActor* UNetDemoFilmingLibrary::SpawnForFilming(const UObject* WorldContextObject, TSubclassOf<AActor> ActorClass, const FTransform& Transform)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->SpawnActor<AActor>(ActorClass, Transform) : nullptr;
}
