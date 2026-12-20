#include "platform/vita/boot.hpp"
#include "platform/sys.hpp"

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

// The game's heap (malloc / new), taken by newlib before main: the New 3DS had about 90 MB. The rest of what the Vita
// gives a game goes to the GPU's pools (platform/vita/gpumem.cpp), which try their sizes from the largest down.
// (The VPK asks for the extended memory budget, ATTRIBUTE2=12 in its param.sfo: CMakeLists.txt)
extern "C" int _newlib_heap_size_user;
int _newlib_heap_size_user = 192 * 1024 * 1024;

// The main thread's stack: the 3DS build's was 256 KB (its RSF's StackSize); twice that here
extern "C" const SceSize sceUserMainThreadStackSize;
const SceSize sceUserMainThreadStackSize = 512 * 1024;

void vitaBoot()
{
	// (VitaSDK's packer reads the stack's size by the symbol's name: a reference keeps the linker from dropping it)
	(void)*(volatile const SceSize*)&sceUserMainThreadStackSize;
	sysInit();
	// Full speed: the CPU at 444 MHz (the most a game may ask for), the bus, the GPU and its crossbar at theirs
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);
	// The main thread on the first core alone: cells stream in on the second, the sound is mixed on the third
	sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0);
}

void vitaQuit(int code)
{
	sceKernelExitProcess(code);
}
