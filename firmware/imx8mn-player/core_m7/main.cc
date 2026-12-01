// Cortex-M7 firmware for the i.MX8MN, bundled with the player: built by its CMake (an ExternalProject), embedded in
// its image, and loaded and started by it (m7.cc), as MP2's A35 does its M33 firmware.
//
// For now it shows it runs: the boot breadcrumbs (as on MP2: mdrivlib's copro_control.hh), then the main loop counts
// in M7::Shared, with the cycle counter, so the A53s can see it run and how fast.
#include "MIMX8MN6_cm7.h"
#include "m7_shared.hh"

extern "C" uint32_t __isr_vector[]; // startup_MIMX8MN6_cm7.S: in the ITCM, at 0

namespace
{
constexpr uint32_t BreadcrumbResetRan = 0xB007C0DE;
constexpr uint32_t BreadcrumbReachedMain = 0xB007C0DF;

volatile M7::Shared &shared() {
	return *reinterpret_cast<volatile M7::Shared *>(__isr_vector[M7::SharedAddrVector]);
}
} // namespace

// Called by SystemInit(), which the startup's Reset_Handler calls first thing
extern "C" void SystemInitHook() {
	shared().breadcrumbs[0] = BreadcrumbResetRan;
}

int main() {
	auto &s = shared();
	s.breadcrumbs[1] = BreadcrumbReachedMain;

	// The cycle counter
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->LAR = 0xC5ACCE55; // (the M7's DWT is locked at reset)
	DWT->CYCCNT = 0;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

	// (Every 256 loops: the shared memory is DDR, so the A53s' traffic to it isn't slowed down)
	uint32_t heartbeat = 0;
	while (true) {
		for (unsigned i = 0; i < 256; i++)
			__NOP();
		s.cycles = DWT->CYCCNT;
		s.heartbeat = ++heartbeat;
	}
}
