#pragma once

/**
 * The switch between the two dashes the project compares, console variable netdemo.Mode:
 * 0, "before": the stock GAS dash, whose activation request goes to the server as a reliable RPC and nothing else;
 * 1, "after": the request travels inside the character moves, and the server starts the dash when the client did.
 * Read by the owning client when it activates an ability, and by the HUD. The server never reads it: the RPC of a request
 * that travels in moves carries the tag Request.InMoves, and the server acts on every other RPC as GAS does.
 */
namespace NetDemoMode
{
	ONLINETHIRDPERSON_API bool SendsActivationInMoves();
}
