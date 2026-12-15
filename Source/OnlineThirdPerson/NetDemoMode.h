#pragma once

/**
 * The switch between the two dashes the project compares, console variable netdemo.Mode:
 * 0, "before": the stock GAS dash, whose activation request goes to the server as a reliable RPC and nothing else;
 * 1, "after": the same request also travels inside the character move that starts the dash.
 * Read by the owning client when it activates an ability, and by the HUD. The server never reads it: it serves
 * whichever request arrives.
 */
namespace NetDemoMode
{
	bool SendsActivationInMoves();
}
