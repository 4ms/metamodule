#pragma once
#include "drivers/sdcard_conf.hh"
#include "fsl_iomuxc.h"

namespace MetaModule
{

// p1's microSD slot (CON1201), on uSDHC2 through the SOM adapter. The traces are long (SOM, adapter, p1): 4-bit at
// 25 MHz passes the Write Stress Test's read-back checks, 50 MHz (high speed) gave short reads. No card detect: p1 has
// none (and its DAT3 pull-up rules out DAT3 detect), so a card is present if it answers. Its power is always on (p1's
// 3.3V).
struct SDCardConf : mdrivlib::DefaultSDCardConf {
	static constexpr uint32_t SDPeriphNum = 2;
	static constexpr Width width = Wide4;
	static constexpr uint32_t speed_hz = 25'000'000;

	static constexpr CardDetect card_detect = CardDetect::None;

	static void init_pins() {
		// 0x190/0x1d0: pull-up (CMD/DATA), hysteresis, drive strength X1, slow slew (up to 50 MHz)
		IOMUXC_SetPinMux(IOMUXC_SD2_CLK_USDHC2_CLK, 0);
		IOMUXC_SetPinConfig(IOMUXC_SD2_CLK_USDHC2_CLK, 0x190);
		IOMUXC_SetPinMux(IOMUXC_SD2_CMD_USDHC2_CMD, 0);
		IOMUXC_SetPinConfig(IOMUXC_SD2_CMD_USDHC2_CMD, 0x1d0);
		IOMUXC_SetPinMux(IOMUXC_SD2_DATA0_USDHC2_DATA0, 0);
		IOMUXC_SetPinConfig(IOMUXC_SD2_DATA0_USDHC2_DATA0, 0x1d0);
		IOMUXC_SetPinMux(IOMUXC_SD2_DATA1_USDHC2_DATA1, 0);
		IOMUXC_SetPinConfig(IOMUXC_SD2_DATA1_USDHC2_DATA1, 0x1d0);
		IOMUXC_SetPinMux(IOMUXC_SD2_DATA2_USDHC2_DATA2, 0);
		IOMUXC_SetPinConfig(IOMUXC_SD2_DATA2_USDHC2_DATA2, 0x1d0);
		IOMUXC_SetPinMux(IOMUXC_SD2_DATA3_USDHC2_DATA3, 0);
		IOMUXC_SetPinConfig(IOMUXC_SD2_DATA3_USDHC2_DATA3, 0x1d0);
		// VSELECT -> the SOM's PMIC SD_VSEL: low = NVCC_SD2 at 3.3V (the driver keeps it low)
		IOMUXC_SetPinMux(IOMUXC_GPIO1_IO04_USDHC2_VSELECT, 0);
		IOMUXC_SetPinConfig(IOMUXC_GPIO1_IO04_USDHC2_VSELECT, 0x1d0);
	}
};

} // namespace MetaModule
