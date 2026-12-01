// The hardware side of the player: CPU clock, starting cores, timers. Built with mdrivlib's imx8mn_ca53 target.
#include "platform.hh"
#include "drivers/arm_pll.hh"
#include "drivers/pca9450.hh"
#include "drivers/secondary_core_control.hh"
#include "drivers/system_reg.hh"
#include "fsl_clock.h"
#include "fsl_iomuxc.h"
#include <cstdio>

using namespace mdrivlib;

extern "C" void aux_core_startup(); // boot/aux_core_startup.s
extern "C" void udelay(unsigned int us);

namespace
{
void (*aux_entry)(uint64_t) = nullptr;

constexpr uint32_t I2c1ClockHz = 24'000'000;

void i2c1_init() {
	CLOCK_SetRootMux(kCLOCK_RootI2c1, kCLOCK_I2cRootmuxOsc24M);
	CLOCK_SetRootDivider(kCLOCK_RootI2c1, 1, 1);
	IOMUXC_SetPinMux(IOMUXC_I2C1_SCL_I2C1_SCL, 1U);
	IOMUXC_SetPinConfig(IOMUXC_I2C1_SCL_I2C1_SCL, 0x1C3);
	IOMUXC_SetPinMux(IOMUXC_I2C1_SDA_I2C1_SDA, 1U);
	IOMUXC_SetPinConfig(IOMUXC_I2C1_SDA_I2C1_SDA, 0x1C3);
}

// This core's clock, from the PMU cycle counter over 10ms of the generic timer
uint32_t measure_cpu_MHz() {
	uint64_t pmcr;
	asm volatile("mrs %0, pmcr_el0" : "=r"(pmcr));
	pmcr = (pmcr & ~(1ULL << 3)) | 1;
	asm volatile("msr pmcr_el0, %0" ::"r"(pmcr));
	asm volatile("msr pmccfiltr_el0, xzr");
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
} // namespace

// Cores 1-3 start here (boot/aux_core_startup.s), at EL1 with the MMU on
extern "C" void aux_main(uint64_t context) {
	if (aux_entry)
		aux_entry(context);
	while (true)
		asm volatile("wfi");
}

namespace Platform
{

uint32_t set_cpu_clock(uint32_t MHz, uint32_t vdd_arm_mV) {
	i2c1_init();
	PCA9450 pmic{I2C1, I2c1ClockHz};

	auto arm = pmic.vdd_arm_mV();
	if (!arm) {
		printf("PMIC: no response on I2C1, leaving the CPU clock alone\n");
		return measure_cpu_MHz();
	}

	if (*arm < vdd_arm_mV) {
		if (!pmic.set_vdd_arm_mV(vdd_arm_mV)) {
			printf("PMIC: couldn't set VDD_ARM to %u mV\n", unsigned(vdd_arm_mV));
			return measure_cpu_MHz();
		}
		udelay(1000);
	}

	if (!ArmPll::set_MHz(MHz))
		printf("ARM PLL didn't lock at %u MHz\n", unsigned(MHz));

	return measure_cpu_MHz();
}

bool set_ddr_self_refresh(bool enable) {
	// DDRC PWRCTL: bit 0 = selfref_en (a dynamic field: can be changed while the DDR is in use)
	auto pwrctl = reinterpret_cast<volatile uint32_t *>(0x3d400030);
	bool was = *pwrctl & 1;
	*pwrctl = enable ? (*pwrctl | 1) : (*pwrctl & ~1u);
	return was;
}

int64_t start_core(uint32_t core, void (*entry)(uint64_t), uint64_t context) {
	aux_entry = entry;
	return SecondaryCore::start(core, aux_core_startup, context);
}

uint32_t core_id() {
	return get_core_id();
}

uint64_t ticks() {
	return read_cntpct();
}

uint64_t ticks_per_sec() {
	return read_cntfreq();
}

} // namespace Platform
