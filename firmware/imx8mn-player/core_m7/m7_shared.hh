#pragma once
// Shared by the M7 firmware (core_m7) and the A53s (m7.cc)
#include <cstdint>

namespace M7
{

// What the A53s and the M7 share. It's in DDR, in the A53s' non-cacheable memory (.noncachable), which the M7 sees
// at the same address, also uncached (its default memory map makes 0x40000000-0x5FFFFFFF Device memory).
//
// (Not in the M7's TCMs: the A53s can read and write them while the M7 is held in reset, but once it runs, every
// A53 read returns the same stale word.)
//
// The A53s put its address in the M7's vector table, in reserved word SharedAddrVector, before starting it.
struct Shared {
	uint32_t breadcrumbs[2]; // CoproController::BreadcrumbResetRan, BreadcrumbReachedMain
	uint32_t heartbeat;		 // counts up in the M7's main loop (every 256 loops)
	uint32_t cycles;		 // the M7's cycle counter (DWT CYCCNT), as of the last heartbeat
	uint32_t cpu_hz;		 // the M7's clock (the A53s set it before starting it)
	uint32_t messages;		 // messages the M7 has received (MU channel 0)
};

constexpr unsigned SharedAddrVector = 10; // offset 0x28 (words 7-10 are reserved)

} // namespace M7
