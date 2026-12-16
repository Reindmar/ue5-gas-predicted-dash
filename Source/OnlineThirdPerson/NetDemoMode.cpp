#include "NetDemoMode.h"

#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarMode(
		TEXT("netdemo.Mode"),
		0,
		TEXT("Which dash the project shows. 0: before, the stock GAS dash (activation by reliable RPC). ")
		TEXT("1: after, the activation request travels inside the character moves, with the time the dash started."));
}

bool NetDemoMode::SendsActivationInMoves()
{
	return CVarMode.GetValueOnGameThread() != 0;
}
