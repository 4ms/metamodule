#pragma once
#include "drivers/sdcard_conf.hh"
#include "fsl_iomuxc.h"

namespace MetaModule
{

// 8MNANOLPD4-EVK microSD slot: uSDHC2. Pins and pad settings as in Linux's imx8mn-evk.dtsi.
struct SDCardConf : mdrivlib::DefaultSDCardConf {
	static constexpr uint32_t SDPeriphNum = 2;
	static constexpr Width width = Wide4;

	static constexpr CardDetect card_detect = CardDetect::GPIOLow;
	static constexpr GPIOPin CardDetectPin{1, 15}; // GPIO1_IO15 (SD2_CD_B)
	static constexpr GPIOPin PowerPin{2, 19};	   // SD2_RESET_B as GPIO2_IO19: enables VSD_3V3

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
		// VSELECT -> PMIC SD_VSEL: low = NVCC_SD2 at 3.3V (the driver keeps it low)
		IOMUXC_SetPinMux(IOMUXC_GPIO1_IO04_USDHC2_VSELECT, 0);
		IOMUXC_SetPinConfig(IOMUXC_GPIO1_IO04_USDHC2_VSELECT, 0x1d0);

		IOMUXC_SetPinMux(IOMUXC_GPIO1_IO15_GPIO1_IO15, 0);
		IOMUXC_SetPinConfig(IOMUXC_GPIO1_IO15_GPIO1_IO15, 0x1c4);
		IOMUXC_SetPinMux(IOMUXC_SD2_RESET_B_GPIO2_IO19, 0);
		IOMUXC_SetPinConfig(IOMUXC_SD2_RESET_B_GPIO2_IO19, 0x41);
	}
};

} // namespace MetaModule
