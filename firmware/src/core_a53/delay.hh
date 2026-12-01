#pragma once
#include <cstdint>

extern "C" uint32_t HAL_GetTick();
extern "C" void mdelay(unsigned int ms);

inline uint64_t get_time() {
	return HAL_GetTick();
}

inline void delay_ms(uint32_t ms) {
	mdelay(ms);
}
