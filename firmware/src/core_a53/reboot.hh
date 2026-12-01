#pragma once
#include <cstdint>

// prox version of src/core_a7/reboot.hh: the watchdog (WDOG1) resets the SoC (WCR.SRS = 0: software reset)
inline void reboot_system() {
	*reinterpret_cast<volatile uint16_t *>(0x30280000) = 0;
	while (true)
		asm volatile("wfi");
}
