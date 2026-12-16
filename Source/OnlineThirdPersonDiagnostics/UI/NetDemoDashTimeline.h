#pragma once

#include "UI/NetDemoHudCanvas.h"

class UWorld;

/**
 * The picture of the local player's last dashes: when each of the three machines began to show the dash, counted from the key
 * press, and where the server corrected it. Only reads the measurements of this client's world.
 */
namespace NetDemoDashTimeline
{
	void Draw(FNetDemoHudCanvas& HudCanvas, const UWorld& World, int32 PlayerId, const FNetDemoHudCanvas::FPlacement& Placement);
}
