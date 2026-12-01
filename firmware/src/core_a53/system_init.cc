// prox: called by mdrivlib's startup_ca53.s just before the C++ static constructors and main()
#include "drivers/arm_pll.hh"
#include "drivers/i2c.hh"
#include "drivers/pca9450.hh"
#include "fsl_clock.h"
#include "fsl_iomuxc.h"

extern "C" void udelay(unsigned int us);

extern "C" {
uint32_t SystemCoreClock = 1'200'000'000; // set by system_init()
}

namespace
{
// The A53 clock: 1.5 GHz needs VDD_ARM at 1.0V (the PMIC's BUCK2, on I2C1). As imx8mn-player does.
constexpr uint32_t CpuMHz = 1500;
constexpr uint32_t VddArm_mV = 1000;

void set_cpu_clock() {
	CLOCK_SetRootMux(kCLOCK_RootI2c1, kCLOCK_I2cRootmuxOsc24M);
	CLOCK_SetRootDivider(kCLOCK_RootI2c1, 1, 1);
	IOMUXC_SetPinMux(IOMUXC_I2C1_SCL_I2C1_SCL, 1U);
	IOMUXC_SetPinConfig(IOMUXC_I2C1_SCL_I2C1_SCL, 0x1C3);
	IOMUXC_SetPinMux(IOMUXC_I2C1_SDA_I2C1_SDA, 1U);
	IOMUXC_SetPinConfig(IOMUXC_I2C1_SDA_I2C1_SDA, 0x1C3);

	mdrivlib::PCA9450 pmic{I2C1, 24'000'000};
	auto arm = pmic.vdd_arm_mV();
	if (!arm)
		return; // no PMIC: leave the clock as U-Boot set it
	if (*arm < VddArm_mV) {
		if (!pmic.set_vdd_arm_mV(VddArm_mV))
			return;
		udelay(1000);
	}
	if (mdrivlib::ArmPll::set_MHz(CpuMHz))
		SystemCoreClock = CpuMHz * 1'000'000;
}

// DDR self-refresh: U-Boot/TF-A leave it on, entered after ~2.5us without DDR traffic. Real-time audio leaves the
// DDR idle between blocks, and the exits add latency (up to 5 points of load: see imx8mn-player/README.md).
// DDRC PWRCTL bit 0 = selfref_en (a dynamic field: can be changed while the DDR is in use)
void disable_ddr_self_refresh() {
	auto pwrctl = reinterpret_cast<volatile uint32_t *>(0x3d400030);
	*pwrctl = *pwrctl & ~1u;
}
} // namespace

extern "C" void system_init() {
	set_cpu_clock();
	disable_ddr_self_refresh();
}
