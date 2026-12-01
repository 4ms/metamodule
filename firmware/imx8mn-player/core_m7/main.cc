// Cortex-M7 firmware for the i.MX8MN, bundled with the player: built by its CMake (an ExternalProject), embedded in
// its image, and loaded and started by it (m7.cc), as MP2's A35 does its M33 firmware.
//
// - Boot breadcrumbs (as on MP2: mdrivlib's copro_control.hh), a heartbeat and the cycle counter, in the memory it
//   shares with the A53s (m7_shared.hh)
// - Its console on UART4 (console.cc): a banner, then a status line every second
// - Messages from the A53s on the MU (mu.hh), channel 0: it answers each one with the word + 1, in the interrupt
#include "MIMX8MN6_cm7.h"
#include "console.hh"
#include "m7_shared.hh"
#include "mu.hh"
#include <cstdio>

extern "C" uint32_t __isr_vector[]; // startup_MIMX8MN6_cm7.S: in the ITCM, at 0

namespace
{
constexpr uint32_t BreadcrumbResetRan = 0xB007C0DE;
constexpr uint32_t BreadcrumbReachedMain = 0xB007C0DF;

volatile M7::Shared &shared() {
	return *reinterpret_cast<volatile M7::Shared *>(__isr_vector[M7::SharedAddrVector]);
}

// The MPU, as NXP's EVK examples set it (board.c: BOARD_InitMemory()), minus FlexSPI. The default memory map would
// make 0x20000000-0x3FFFFFFF (the peripherals) cacheable Normal memory.
void init_mpu() {
	ARM_MPU_Disable();
	// 0x00000000-0x3FFFFFFF: Device, not executable (the peripherals, and OCRAM)
	ARM_MPU_SetRegion(ARM_MPU_RBAR(0, 0x00000000), ARM_MPU_RASR(1, ARM_MPU_AP_FULL, 0, 0, 0, 1, 0, ARM_MPU_REGION_SIZE_1GB));
	// The ITCM and DTCM: Normal, not cached (TCMs aren't)
	ARM_MPU_SetRegion(ARM_MPU_RBAR(1, 0x00000000), ARM_MPU_RASR(0, ARM_MPU_AP_FULL, 1, 1, 0, 0, 0, ARM_MPU_REGION_SIZE_128KB));
	ARM_MPU_SetRegion(ARM_MPU_RBAR(2, 0x20000000), ARM_MPU_RASR(0, ARM_MPU_AP_FULL, 1, 1, 0, 0, 0, ARM_MPU_REGION_SIZE_128KB));
	// DDR: Normal, not cached (the memory shared with the A53s is there)
	ARM_MPU_SetRegion(ARM_MPU_RBAR(3, 0x40000000), ARM_MPU_RASR(0, ARM_MPU_AP_FULL, 1, 1, 0, 0, 0, ARM_MPU_REGION_SIZE_1GB));
	ARM_MPU_SetRegion(ARM_MPU_RBAR(4, 0x80000000), ARM_MPU_RASR(0, ARM_MPU_AP_FULL, 1, 1, 0, 0, 0, ARM_MPU_REGION_SIZE_1GB));
	ARM_MPU_Enable(MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_HFNMIENA_Msk);
}

void init_cycle_counter() {
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->LAR = 0xC5ACCE55; // (the M7's DWT is locked at reset)
	DWT->CYCCNT = 0;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void init_messages() {
	MU::m7_side().CR = MU::CR_RIE(0);
	NVIC_SetPriority(MU_M7_IRQn, 1);
	NVIC_EnableIRQ(MU_M7_IRQn);
}
} // namespace

// A message from the A53s: answer it with the word + 1
extern "C" void MU_M7_IRQHandler() {
	auto &mu = MU::m7_side();
	if (mu.SR & MU::SR_RF(0)) {
		auto msg = mu.RR[0];
		shared().messages = shared().messages + 1;
		// (The A53s wait for each answer before sending again, so the transmit register is empty)
		mu.TR[0] = msg + 1;
	}
	__DSB();
}

// Called by SystemInit(), which the startup's Reset_Handler calls first thing
extern "C" void SystemInitHook() {
	shared().breadcrumbs[0] = BreadcrumbResetRan;
}

int main() {
	auto &s = shared();
	s.breadcrumbs[1] = BreadcrumbReachedMain;

	init_mpu();
	init_cycle_counter();
	Console::init();
	auto hz = s.cpu_hz;
	printf("\nM7: running at %u MHz. Console on UART4, messages on the MU\n", unsigned(hz / 1'000'000));

	init_messages();

	uint32_t heartbeat = 0;
	uint32_t last_print = DWT->CYCCNT;
	uint32_t seconds = 0;
	uint32_t last_messages = 0;
	while (true) {
		for (unsigned i = 0; i < 256; i++)
			__NOP();
		auto now = DWT->CYCCNT;
		s.cycles = now;
		s.heartbeat = ++heartbeat;

		if (hz && now - last_print >= hz) {
			last_print += hz;
			seconds++;
			auto messages = s.messages;
			printf("M7: %u s, %u messages (%u in the last second)\n",
				   unsigned(seconds),
				   unsigned(messages),
				   unsigned(messages - last_messages));
			last_messages = messages;
		}
	}
}
