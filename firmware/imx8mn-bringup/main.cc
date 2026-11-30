// i.MX8MN A53 bring-up test (Phase 1 of the MetaModule Pro port exploration).
//
// Checks, on the 8MNANOLPD4-EVK:
// - boot: BL31 (or a debugger) -> EL2 -> EL1, MMU and caches on, C++ constructors
// - console on UART2
// - GICv3: each core's physical timer (a PPI) and SGIs from core 0 (per-core redistributors)
// - PSCI CPU_ON: cores 1-3 start, each on its own stack
// - all four cores run the same busy loop at once, and take the same time
// - CPU clock: VDD_ARM raised on the PMIC (I2C1), then the ARM PLL set to 1.5 GHz (U-Boot leaves 1.2 GHz)
#include "console.hh"
#include "drivers/arm_pll.hh"
#include "drivers/pca9450.hh"
#include "drivers/interrupt.hh"
#include "drivers/secondary_core_control.hh"
#include "drivers/smp.hh"
#include "drivers/system_reg.hh"
#include <array>
#include <atomic>
#include <cstdint>
#include "fsl_clock.h"
#include "fsl_iomuxc.h"

using namespace mdrivlib;

extern "C" void aux_core_startup(); // boot/aux_core_startup.s
extern "C" uint32_t HAL_GetTick();	// drivers/hal_cnt.cc
extern "C" void udelay(unsigned int us); // drivers/hal_cnt.cc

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

// Linux's OPP for this part: 1.5 GHz at 1.00V
constexpr uint32_t CpuMHz = 1500;
constexpr uint32_t VddArm_mV = 1000;

// I2C1 (PMIC): pins and a 24 MHz clock root. U-Boot has done this already, but SPL alone may not have.
constexpr uint32_t I2c1ClockHz = 24'000'000;
void i2c1_init() {
	CLOCK_SetRootMux(kCLOCK_RootI2c1, kCLOCK_I2cRootmuxOsc24M);
	CLOCK_SetRootDivider(kCLOCK_RootI2c1, 1, 1);
	// Same pad setting as NXP's device tree (0x1c3: pull-up, hysteresis, drive strength), with SION
	IOMUXC_SetPinMux(IOMUXC_I2C1_SCL_I2C1_SCL, 1U);
	IOMUXC_SetPinConfig(IOMUXC_I2C1_SCL_I2C1_SCL, 0x1C3);
	IOMUXC_SetPinMux(IOMUXC_I2C1_SDA_I2C1_SDA, 1U);
	IOMUXC_SetPinConfig(IOMUXC_I2C1_SDA_I2C1_SDA, 0x1C3);
}

// Measures this core's clock with the PMU cycle counter over 10ms of the generic timer
uint32_t measure_cpu_MHz() {
	uint64_t pmcr;
	asm volatile("mrs %0, pmcr_el0" : "=r"(pmcr));
	pmcr = (pmcr & ~(1ULL << 3)) | 1; // D = 0 (count every cycle), E = 1
	asm volatile("msr pmcr_el0, %0" ::"r"(pmcr));
	asm volatile("msr pmccfiltr_el0, xzr"); // count at EL0 and EL1
	asm volatile("msr pmcntenset_el0, %0" ::"r"(1ULL << 31));
	asm volatile("isb");

	auto window = read_cntfreq() / 100;
	auto t0 = read_cntpct();
	while (read_cntpct() == t0)
		;
	t0 = read_cntpct();
	uint64_t c0, c1;
	asm volatile("isb; mrs %0, pmccntr_el0" : "=r"(c0));
	while (read_cntpct() - t0 < window)
		;
	asm volatile("isb; mrs %0, pmccntr_el0" : "=r"(c1));
	return uint32_t((c1 - c0) * 100 / 1'000'000);
}

// Raise VDD_ARM, wait for it to settle, then raise the PLL
void set_cpu_clock() {
	i2c1_init();
	PCA9450 pmic{I2C1, I2c1ClockHz};

	auto id = pmic.read(PCA9450::DEV_ID);
	auto arm = pmic.vdd_arm_mV();
	auto soc = pmic.vdd_soc_mV();
	if (!id || !arm || !soc) {
		log("PMIC: no response on I2C1. Leaving the CPU clock at %u MHz\n", unsigned(measure_cpu_MHz()));
		return;
	}
	log("PMIC: PCA9450 ID 0x%02x, VDD_SOC %u mV, VDD_ARM %u mV\n", *id, unsigned(*soc), unsigned(*arm));
	log("CPU clock: ARM PLL %u MHz, cores on %s, measured %u MHz\n",
		unsigned(ArmPll::get_MHz()),
		ArmPll::cores_on_pll() ? "PLL" : "step clock",
		unsigned(measure_cpu_MHz()));

	if (*arm < VddArm_mV) {
		if (!pmic.set_vdd_arm_mV(VddArm_mV)) {
			log("PMIC: couldn't set VDD_ARM to %u mV\n", unsigned(VddArm_mV));
			return;
		}
		udelay(1000); // the ramp takes ~12us at 12.5mV/us; be generous
	}

	if (!ArmPll::set_MHz(CpuMHz)) {
		log("ARM PLL didn't lock at %u MHz (cores left on the 800 MHz step clock)\n", unsigned(CpuMHz));
		return;
	}

	log("Now: VDD_ARM %u mV, ARM PLL %u MHz, measured %u MHz\n",
		unsigned(pmic.vdd_arm_mV().value_or(0)),
		unsigned(ArmPll::get_MHz()),
		unsigned(measure_cpu_MHz()));
}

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

	set_cpu_clock();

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
