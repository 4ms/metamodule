#include "drivers/cache.hh"
#include "drivers/stm32xx.h"
#include "ld.h"
#include <cstring>

extern "C" char _sdma_nc[]; // linker script
extern "C" char _edma_nc[];

// The M7's clock, set by the A53s (core_a53/copro.hh)
uint32_t SystemCoreClock = 600'000'000;

// Called by mdrivlib's startup_cm7.cc before the C++ static constructors.
//
// MPU: as NXP's BOARD_InitMemory() and MP2's M33 (core_m33/system_init.cc). The default memory map (PRIVDEFENA) is
// the background: in it, 0x80000000-0x9FFFFFFF (our DDR) is Normal write-back cacheable and executable. But it also
// makes 0x20000000-0x3FFFFFFF (the peripherals) Normal memory, so:
// Region 0: 0x00000000-0x3FFFFFFF (boot ROM, TCMs, OCRAM, peripherals): Device, not executable.
// Region 1: 0x40000000-0x7FFFFFFF (the A53s' image and heap: we only touch the heap, to serve the developer drive,
//           whose memory the A53s allocate at the top of their heap): non-cacheable.
// Region 2: the M7's own memory (code, data, heap in DDR): write-through cacheable. Not write-back: on the EVK, the
//           M7's write-backs of dirty lines to DDR never arrive (measured: after SCB_CleanDCache(), memory still
//           held what was there before the M7 started, and LittleFS crashed on the stale data once lines were
//           evicted). Its plain stores do arrive (write-through, non-cacheable). NXP's own M7 examples don't cache
//           DDR at all. Build with M7_DDR_WRITEBACK to try write-back again.
// Region 3: .dma_nc at its top, for DMA descriptors and buffers (the SD card's ADMA, USB): non-cacheable.
// Region 4: the memory shared with the A53s, which isn't cache-coherent with the M7: non-cacheable, shareable.
// Regions 5, 6: the ITCM and DTCM (the stack): Normal, non-cacheable (the TCMs aren't cached anyway).
// (ARMv7-M MPU regions are powers of 2, aligned to their size; higher numbered regions take priority.)
//
// Then the caches go on.

namespace
{
uint32_t size_field(uint32_t bytes) {
	// RASR.SIZE: region size is 2^(SIZE+1)
	return (31 - __builtin_clz(bytes)) - 1;
}

void set_region(uint32_t num, uint32_t base, uint32_t size, uint32_t attr) {
	MPU->RNR = num;
	MPU->RBAR = base;
	MPU->RASR = attr | (size_field(size) << MPU_RASR_SIZE_Pos) | MPU_RASR_ENABLE_Msk;
}

// TEX/C/B/S encodings (ARMv7-M ARM, B3.5.7)
constexpr uint32_t NormalWBWA = (1u << MPU_RASR_TEX_Pos) | MPU_RASR_C_Msk | MPU_RASR_B_Msk;
constexpr uint32_t NormalWT = MPU_RASR_C_Msk; // TEX 0, C 1, B 0: write-through, no write-allocate
constexpr uint32_t NormalNonCacheable = (1u << MPU_RASR_TEX_Pos);
constexpr uint32_t Shareable = MPU_RASR_S_Msk;
constexpr uint32_t FullAccess = (3u << MPU_RASR_AP_Pos);
constexpr uint32_t NoExec = MPU_RASR_XN_Msk;
constexpr uint32_t Device = MPU_RASR_B_Msk | MPU_RASR_S_Msk;
} // namespace

extern "C" void system_init() {
	ARM_MPU_Disable();

	const auto m7_region = reinterpret_cast<uint32_t>(_M7_REGION);
	const auto m7_region_sz = reinterpret_cast<uint32_t>(_M7_REGION_SZ);
	const auto dma_nc = reinterpret_cast<uint32_t>(_sdma_nc);
	const auto dma_nc_sz = reinterpret_cast<uint32_t>(_M7_REGION_END) - dma_nc;
	const auto shared = reinterpret_cast<uint32_t>(_SHAREDMEM);
	const auto shared_sz = reinterpret_cast<uint32_t>(_SHAREDMEM_SZ);

	set_region(0, 0x00000000, 0x40000000, Device | FullAccess | NoExec);
	set_region(1, 0x40000000, 0x40000000, NormalNonCacheable | Shareable | FullAccess | NoExec);
#if defined(M7_DDR_WRITEBACK)
	set_region(2, m7_region, m7_region_sz, NormalWBWA | FullAccess);
#else
	set_region(2, m7_region, m7_region_sz, NormalWT | FullAccess);
#endif
	set_region(3, dma_nc, dma_nc_sz, NormalNonCacheable | Shareable | FullAccess | NoExec);
	set_region(4, shared, shared_sz, NormalNonCacheable | Shareable | FullAccess | NoExec);
	set_region(5, 0x00000000, 128 * 1024, NormalNonCacheable | FullAccess);
	set_region(6, 0x20000000, 128 * 1024, NormalNonCacheable | FullAccess);

	ARM_MPU_Enable(MPU_CTRL_PRIVDEFENA_Msk);

	// .dma_nc is NOLOAD and isn't part of .bss
	std::memset(_sdma_nc, 0, _edma_nc - _sdma_nc);

	mdrivlib::SystemCache::enable_icache();
#ifndef M7_DCACHE_TEST_OFF
	mdrivlib::SystemCache::enable_dcache();
#endif
}
