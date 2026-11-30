// i.MX8MN A53 bring-up test (Phase 1 of the MetaModule Pro port exploration).
//
// Checks, on the 8MNANOLPD4-EVK:
// - boot: BL31 (or a debugger) -> EL2 -> EL1, MMU and caches on, C++ constructors
// - console on UART2
// - GICv3: each core's physical timer (a PPI) and SGIs from core 0 (per-core redistributors)
// - PSCI CPU_ON: cores 1-3 start, each on its own stack
// - all four cores run the same busy loop at once, and take the same time
#include "console.hh"
#include "drivers/interrupt.hh"
#include "drivers/secondary_core_control.hh"
#include "drivers/smp.hh"
#include "drivers/system_reg.hh"
#include <array>
#include <atomic>
#include <cstdint>

using namespace mdrivlib;

extern "C" void aux_core_startup(); // boot/aux_core_startup.s
extern "C" uint32_t HAL_GetTick();	// drivers/hal_cnt.cc

namespace
{
constexpr uint32_t NumCores = SecondaryCore::NumCores;
constexpr uint32_t TimerHz = 100;

uint32_t timer_period_ticks;

std::array<std::atomic<uint32_t>, NumCores> timer_ticks{};
std::array<std::atomic<uint32_t>, NumCores> sgi_count{};
std::array<std::atomic<bool>, NumCores> core_ready{};
std::array<std::atomic<bool>, NumCores> work_done{};
std::array<uint64_t, NumCores> work_result{};
std::array<uint32_t, NumCores> work_us{};
std::atomic<bool> go{false};

uint32_t current_el() {
	return get_current_el();
}

// Per-core interrupts (the timer PPI and the SGI) are enabled in each core's own redistributor,
// so every core calls this.
void enable_this_cores_irqs() {
	InterruptControl::set_irq_priority(NonSecurePhyTimer_IRQn, 2, 0);
	InterruptControl::enable_irq(NonSecurePhyTimer_IRQn, InterruptControl::LevelTriggered);

	InterruptControl::set_irq_priority(Software1_IRQn, 1, 0);
	InterruptControl::enable_irq(Software1_IRQn);

	set_cntp_tval_ticks(timer_period_ticks);
	cntp_irq_enable(true);
	cntp_enable(true);
}

// The same integer + float work on every core
uint64_t busy_work() {
	uint64_t x = 0x9E3779B97F4A7C15ULL;
	float f = 0.f;
	for (uint32_t i = 0; i < 20'000'000; i++) {
		x ^= x << 13;
		x ^= x >> 7;
		x ^= x << 17;
		f = f * 0.999f + float(x & 0xFFFF) * 1e-5f;
	}
	return x ^ uint64_t(f);
}

void run_work(uint32_t core) {
	while (!go.load(std::memory_order_acquire))
		;
	auto start = read_cntpct();
	work_result[core] = busy_work();
	auto ticks = read_cntpct() - start;
	work_us[core] = uint32_t(ticks / (read_cntfreq() / 1'000'000));
	work_done[core].store(true, std::memory_order_release);
}

} // namespace

// Cores 1-3 start here (from aux_core_startup), at EL1 with the MMU on
extern "C" void aux_main(uint64_t context_id) {
	auto core = get_core_id();
	log("Core %u: EL%u, context_id 0x%llx, SP %p\n",
		unsigned(core),
		unsigned(current_el()),
		(unsigned long long)context_id,
		__builtin_frame_address(0));

	enable_this_cores_irqs();
	core_ready[core].store(true, std::memory_order_release);

	run_work(core);

	while (true)
		asm volatile("wfi");
}

int main() {
	uint64_t mpidr;
	asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
	auto psci = SecondaryCore::psci_version();

	log("\nCore 0: EL%u, MPIDR 0x%llx, CNTFRQ %llu Hz\n",
		unsigned(current_el()),
		(unsigned long long)mpidr,
		(unsigned long long)read_cntfreq());
	log("PSCI version %u.%u\n", psci >> 16, psci & 0xFFFF);
	log("GIC: %u interrupt IDs, ARE %s\n",
		32U * ((GIC_DistributorInfo() & 0x1FU) + 1U),
		GIC_GetARE() ? "on" : "off");

	timer_period_ticks = read_cntfreq() / TimerHz;

	// The ISR table is shared by all cores: register the handlers once, before starting the others
	InterruptManager::register_isr(NonSecurePhyTimer_IRQn, [] {
		timer_ticks[get_core_id()].fetch_add(1, std::memory_order_relaxed);
		set_cntp_tval_ticks(timer_period_ticks); // clears the (level) interrupt
	});
	InterruptManager::register_isr(Software1_IRQn,
								   [] { sgi_count[get_core_id()].fetch_add(1, std::memory_order_relaxed); });

	enable_this_cores_irqs();
	core_ready[0] = true;

	for (uint32_t core = 1; core < NumCores; core++) {
		auto err = SecondaryCore::start(core, aux_core_startup, 0xC0DE0000 + core);
		log("Starting core %u: PSCI CPU_ON returned %lld\n", unsigned(core), (long long)err);
	}

	// Wait for them
	auto start = HAL_GetTick();
	for (uint32_t core = 1; core < NumCores; core++) {
		while (!core_ready[core].load(std::memory_order_acquire)) {
			if (HAL_GetTick() - start > 1000) {
				log("Core %u didn't start (PSCI AFFINITY_INFO = %lld)\n",
					unsigned(core),
					(long long)SecondaryCore::affinity_info(core));
				break;
			}
		}
	}

	// All cores run the same work at the same time
	log("Running the same work on all cores...\n");
	go.store(true, std::memory_order_release);
	run_work(0);
	for (uint32_t core = 0; core < NumCores; core++) {
		auto t0 = HAL_GetTick();
		while (!work_done[core].load(std::memory_order_acquire) && HAL_GetTick() - t0 < 5000)
			;
		if (work_done[core])
			log("  core %u: %u us (result %016llx)\n",
				unsigned(core),
				unsigned(work_us[core]),
				(unsigned long long)work_result[core]);
		else
			log("  core %u: didn't finish\n", unsigned(core));
	}

	// Every second: ping cores 1-3 with an SGI, and show each core's timer ticks and SGIs received
	uint32_t seconds = 0;
	auto last = HAL_GetTick();
	while (true) {
		if (HAL_GetTick() - last >= 1000) {
			last += 1000;
			seconds++;
			SecondaryCore::send_sgi(Software1_IRQn, SMPControl::AllAuxCores);
			log("%3us: timer ticks %u %u %u %u   SGIs %u %u %u %u\n",
				unsigned(seconds),
				unsigned(timer_ticks[0]),
				unsigned(timer_ticks[1]),
				unsigned(timer_ticks[2]),
				unsigned(timer_ticks[3]),
				unsigned(sgi_count[0]),
				unsigned(sgi_count[1]),
				unsigned(sgi_count[2]),
				unsigned(sgi_count[3]));
		}
	}
}
