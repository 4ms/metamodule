#include "etna_port.hh"
#include "drivers/gpu_mix.hh"
#include "drivers/interrupt_control.hh"

namespace etna::port
{

namespace
{
// The command ring the FE runs (etna::Gpu::ring_init()): non-cacheable, so the CPU's writes are visible to the FE
// without cache maintenance
__attribute__((section(".noncachable"))) alignas(64) uint32_t ring[RingDwords];
} // namespace

uint32_t ring_base() {
	return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ring));
}

// GPU_PLL (1200MHz) / 2 = 600MHz: as Linux runs it on the EVK (the device tree says 400MHz: / 3)
constexpr uint32_t GpuCoreDiv = 2;

bool power_up() {
	if (!mdrivlib::GpuMix::init(GpuCoreDiv)) {
		print("etna: GPU power/clocks FAILED\n");
		return false;
	}
	print("etna: GPU core and shader at ", int(mdrivlib::GpuMix::core_clock_hz(GpuCoreDiv) / 1'000'000), " MHz\n");
	return true;
}

// GIC SPI 3: on the A53s, an SPI goes to the core that registers it
void start_irq(mdrivlib::Interrupt::ISRType &&handler) {
	mdrivlib::InterruptManager::register_and_start_isr(GPU3D_IRQn, 1, 1, std::move(handler));
}

void dump_status() {
}

} // namespace etna::port
