#pragma once
#include "drivers/stm32xx.h"
#include <cstdint>
#include <cstdio>

namespace MetaModule
{

// Debug monitor for the M4 main loop. To use it, uncomment the lines in main_m4.cc that create it and call
// start_pass().
// Every 5 seconds it prints the longest time between the starts of two passes of the loop: the longest the M4
// went without running a whole pass, including time spent in interrupts.
//
// Times come from the DWT cycle counter. It wraps every 2^32 cycles (about 20 s at 209 MHz), so a gap longer
// than 10 s is measured with HAL_GetTick() instead, in whole ms.
class LoopPeriodMonitor {
public:
	static constexpr uint32_t ReportIntervalMs = 5000;

	LoopPeriodMonitor() {
		CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
		has_cycle_counter = !(DWT->CTRL & DWT_CTRL_NOCYCCNT_Msk);
		if (has_cycle_counter)
			DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

		cycles_per_us = SystemCoreClock / 1'000'000;
		if (cycles_per_us == 0)
			cycles_per_us = 1;
	}

	// Call at the start of each pass of the loop
	void start_pass() {
		auto now_cycles = DWT->CYCCNT;
		auto now_ms = HAL_GetTick();

		if (!started) {
			started = true;
			window_start_ms = now_ms;
		} else {
			auto ms = now_ms - last_ms;
			auto us = (has_cycle_counter && ms < 10'000) ? (now_cycles - last_cycles) / cycles_per_us : ms * 1000;
			if (us > max_us)
				max_us = us;
			passes++;
		}

		if (now_ms - window_start_ms >= ReportIntervalMs) {
			printf("M4 loop: longest pass %lu us in the last %lu ms (%lu passes)\n",
				   max_us,
				   now_ms - window_start_ms,
				   passes);
			max_us = 0;
			passes = 0;
			window_start_ms = now_ms;

			// Don't count the time taken to print in the next pass
			now_cycles = DWT->CYCCNT;
			now_ms = HAL_GetTick();
		}

		last_cycles = now_cycles;
		last_ms = now_ms;
	}

private:
	bool has_cycle_counter = false;
	bool started = false;
	uint32_t cycles_per_us = 1;
	uint32_t last_cycles = 0;
	uint32_t last_ms = 0;
	uint32_t window_start_ms = 0;
	uint32_t max_us = 0;
	uint32_t passes = 0;
};

} // namespace MetaModule
