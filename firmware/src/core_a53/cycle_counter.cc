#include "drivers/cycle_counter.hh"
#include "drivers/system_reg.hh"

// prox version of mdrivlib's target/imx8mn_ca53/drivers/cycle_counter.cc: the generic timer (8 MHz), as MP2's A35
// uses its generic timer (64 MHz), not the CPU cycle counter. The audio's load measurements (src/audio/audio.cc)
// count in GenericTimerHz ticks (src/audio/overrun_handler.hh).
namespace mdrivlib
{
void CycleCounter::init() {
}

uint32_t CycleCounter::read_cycle_count() {
	return read_cntpct();
}
} // namespace mdrivlib
