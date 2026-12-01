#pragma once
// The hardware side of the player (platform.cc, built with mdrivlib's imx8mn_ca53 target), for the
// engine side (player.cc, built with the headless simulator's headers). They're kept apart because
// both have a drivers/smp.hh, and the engine needs the simulator's stub.
#include <cstdint>

namespace Platform
{

constexpr uint32_t NumCores = 4;

// Raises VDD_ARM and sets the A53 clock (MHz). Returns the measured clock.
uint32_t set_cpu_clock(uint32_t MHz, uint32_t vdd_arm_mV);

// DDR self-refresh: U-Boot/TF-A leave it on, entered after ~2.5us without DDR traffic (DDRC PWRCTL.selfref_en,
// PWRTMG.selfref_to_x32 = 64). Real-time audio leaves the DDR idle between blocks, and the exits add latency:
// measured up to 5 points of load (19% -> 14%) live on a 4-core patch, and up to 2 points (13.2% -> 11.0%) in
// the benchmark. Returns the previous setting.
bool set_ddr_self_refresh(bool enable);

// Starts core 1-3 at entry(context). Returns the PSCI result (0 = OK).
int64_t start_core(uint32_t core, void (*entry)(uint64_t context), uint64_t context);

uint32_t core_id();

// The generic timer (8 MHz on the i.MX8MN)
uint64_t ticks();
uint64_t ticks_per_sec();

} // namespace Platform
