#pragma once
#include "drivers/cache.hh"
#include "drivers/interrupt.hh"
#include "drivers/system_reg.hh"
#include <cstddef>
#include <cstdint>
#include <cstdio>

// prox's port of the etna GPU library (lib/etna, from stm32mp2-baremetal's gpu/): what it needs from the platform.
// The i.MX8MN's GPU is a Vivante GC7000UL (model 0x7000, rev 0x6203), at 0x38000000, on the A53s.

// print(): stm32mp2-baremetal's print.hh, on printf
struct Hex {
	unsigned x;
};
inline void printone(const char *str) {
	printf("%s", str);
}
inline void printone(const unsigned char *str) {
	printf("%s", reinterpret_cast<const char *>(str));
}
inline void printone(int value) {
	printf("%d", value);
}
inline void printone(Hex value) {
	printf("%x", value.x);
}
template<typename... Types>
void print(Types... args) {
	(printone(args), ...);
}

// The generic timer (8MHz on the i.MX8MN)
inline uint64_t read_cntpct() {
	return mdrivlib::read_cntpct();
}
inline uint64_t read_cntfreq() {
	return mdrivlib::read_cntfreq();
}
inline void udelay(uint32_t us) {
	auto ticks = us * (read_cntfreq() / 1'000'000);
	for (auto start = read_cntpct(); read_cntpct() - start < ticks;)
		;
}

inline void dsb_sy() {
	asm volatile("dsb sy" ::: "memory");
}

inline void clean_dcache_range(const volatile void *addr, size_t size) {
	mdrivlib::SystemCache::clean_dcache_by_range(const_cast<void *>(addr), uint32_t(size));
}
inline void invalidate_dcache_range(const volatile void *addr, size_t size) {
	mdrivlib::SystemCache::invalidate_dcache_by_range(const_cast<void *>(addr), uint32_t(size));
}

namespace etna::port
{

constexpr uintptr_t GpuBase = 0x38000000;

// GPU buffers: the top half of the framebuffer region (memory_prox.ld's _FRAMEBUF: 0x86000000, 32MB; the 1080p
// framebuffer takes the first 8MB). Cacheable: etna cleans and invalidates around the GPU's accesses.
constexpr uint32_t PoolBase = 0x87000000;
constexpr uint32_t PoolSize = 16 * 1024 * 1024;

// The command ring: non-cacheable (etna_port.cc)
constexpr uint32_t RingDwords = 4096;
uint32_t ring_base();

// The GPU's MMU: an identity map of the EVK's DDR (2GB at 0x40000000). Whether this core needs it (the STM32MP25's
// did) is to be found out.
constexpr bool UseMmu = true;
constexpr uint32_t DdrBase = 0x40000000;
constexpr uint32_t DdrMB = 2048;

// Power, clocks: after this, the GPU's registers can be reached
bool power_up();

// The GPU's interrupt, on this core
void start_irq(mdrivlib::Interrupt::ISRType &&handler);

// Platform diagnostics, after a GPU timeout or error
void dump_status();

} // namespace etna::port
