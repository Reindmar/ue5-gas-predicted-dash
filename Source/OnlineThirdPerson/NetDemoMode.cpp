#include "NetDemoMode.h"

#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarMode(
		TEXT("netdemo.Mode"),
		0,
		TEXT("Which dash the project shows. 0: before, the stock GAS dash (activation by reliable RPC). ")
		TEXT("1: after, the activation request also travels inside the character move that starts the dash."));
}

bool NetDemoMode::SendsActivationInMoves()
{
	return CVarMode.GetValueOnGameThread() != 0;
}
