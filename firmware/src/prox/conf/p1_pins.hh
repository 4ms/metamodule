#pragma once
#include "drivers/pin.hh"
#include "fsl_iomuxc.h"

// p1's signals on the i.MX8MN's pads, through the SOM adapter (firmware/imx8mn-bringup/ref/imx8mn-adaptor: its
// schematic's first page has this table, and its PCB matches it). The conf/ headers use these; on the EVK they're
// all "no pin".
//
// All are 3.3V pads (SAI3 with the SPDIF pads, SAI5, ECSPI2, SD2, and ENET with NVCC_ENET = 3.3V from the adapter).
// The I2C2/I2C3 buses and the UART2/UART3 lines go through level shifters on the adapter.
// p1 has no pull-ups on the encoders, buttons and INT lines: their pads need theirs.

namespace MetaModule::P1Pins
{
using mdrivlib::GPIO;
using mdrivlib::PinDef;
using mdrivlib::PinNum;

// A pin that only p1 has. The pad is a fsl_iomuxc.h macro in braces: pin(GPIO::_3, PinNum::_23, {IOMUXC_...})
constexpr PinDef pin([[maybe_unused]] GPIO gpio, [[maybe_unused]] PinNum num, [[maybe_unused]] mdrivlib::IomuxPad pad) {
#ifdef PROX_EVK
	return {};
#else
	return {gpio, num, pad};
#endif
}

// The control expanders' INT lines (open drain, active low). The pro's pins in brackets.
constexpr PinDef GpioInt0 = pin(GPIO::_3, PinNum::_21, {IOMUXC_SAI5_RXD0_GPIO3_IO21}); // U1213, 0x23 (PG7)
constexpr PinDef GpioInt1 = pin(GPIO::_3, PinNum::_22, {IOMUXC_SAI5_RXD1_GPIO3_IO22}); // U1211, 0x22 (PB11)
constexpr PinDef GpioInt2 = pin(GPIO::_3, PinNum::_23, {IOMUXC_SAI5_RXD2_GPIO3_IO23}); // U1210, 0x21 (PB2)
constexpr PinDef GpioInt3 = pin(GPIO::_3, PinNum::_24, {IOMUXC_SAI5_RXD3_GPIO3_IO24}); // U1209, 0x24 (PC12)
// The jack sense expander's INT (open drain, active low) (PH9)
constexpr PinDef JackBoardInt = pin(GPIO::_3, PinNum::_20, {IOMUXC_SAI5_RXC_GPIO3_IO20});

// Encoders and buttons, to ground
constexpr PinDef CtlEncA = pin(GPIO::_1, PinNum::_16, {IOMUXC_ENET_MDC_GPIO1_IO16});		// (PC3)
constexpr PinDef CtlEncB = pin(GPIO::_1, PinNum::_17, {IOMUXC_ENET_MDIO_GPIO1_IO17});	// (PC9)
constexpr PinDef CtlEncBut = pin(GPIO::_1, PinNum::_18, {IOMUXC_ENET_TD3_GPIO1_IO18});	// (PH10)
constexpr PinDef NavEncA = pin(GPIO::_1, PinNum::_19, {IOMUXC_ENET_TD2_GPIO1_IO19});		// (PC6)
constexpr PinDef NavEncB = pin(GPIO::_1, PinNum::_20, {IOMUXC_ENET_TD1_GPIO1_IO20});		// (PA10)
constexpr PinDef NavEncBut = pin(GPIO::_1, PinNum::_21, {IOMUXC_ENET_TD0_GPIO1_IO21});	// (PA5)
constexpr PinDef BackBut = pin(GPIO::_1, PinNum::_22, {IOMUXC_ENET_TX_CTL_GPIO1_IO22}); // (PA9)

// Gate inputs (SAI3's RX clock pads: the codec's SAI3 receiver is synchronous to its transmitter)
constexpr PinDef GateIn1 = pin(GPIO::_4, PinNum::_28, {IOMUXC_SAI3_RXFS_GPIO4_IO28}); // (PF0)
constexpr PinDef GateIn2 = pin(GPIO::_4, PinNum::_29, {IOMUXC_SAI3_RXC_GPIO4_IO29});	  // (PC10)

// Headphones: sense (high = plugged in) and amp shutdown (low = on)
constexpr PinDef HpSense = pin(GPIO::_3, PinNum::_25, {IOMUXC_SAI5_MCLK_GPIO3_IO25});	 // (PF2)
constexpr PinDef HpShutdown = pin(GPIO::_3, PinNum::_19, {IOMUXC_SAI5_RXFS_GPIO3_IO19}); // (PF3)

// Codec reset (low = reset)
constexpr PinDef CodecReset = pin(GPIO::_5, PinNum::_5, {IOMUXC_SPDIF_EXT_CLK_GPIO5_IO05}); // (PD2)

// Screen: reset (low = reset), and backlight enable (high = on; the pad is also PWM3_OUT)
constexpr PinDef ScreenReset = pin(GPIO::_5, PinNum::_4, {IOMUXC_SPDIF_RX_GPIO5_IO04});		// (PI6)
constexpr PinDef ScreenLedEnable = pin(GPIO::_5, PinNum::_3, {IOMUXC_SPDIF_TX_GPIO5_IO03}); // (PI5)

// USB-C: the FUSB302's INT_N (open drain, active low), and the 5V source switch (high = source 5V on VBUS)
constexpr PinDef FusbInt = pin(GPIO::_2, PinNum::_12, {IOMUXC_SD2_CD_B_GPIO2_IO12});	  // (PE9)
constexpr PinDef Usb5VEnable = pin(GPIO::_1, PinNum::_23, {IOMUXC_ENET_TXC_GPIO1_IO23}); // (PD13)

// The ESP32-C6: enable and boot (drive open drain: p1 has 10k pull-ups to the ESP's 3.3V), and three of its GPIOs.
// (Its UART is UART4, on the ECSPI2_MOSI and ECSPI2_SCLK pads: conf/wifi_midi_uart_conf.hh)
constexpr PinDef EspEnable = pin(GPIO::_1, PinNum::_24, {IOMUXC_ENET_RX_CTL_GPIO1_IO24});
constexpr PinDef EspBoot = pin(GPIO::_1, PinNum::_25, {IOMUXC_ENET_RXC_GPIO1_IO25});
constexpr PinDef EspGpio8 = pin(GPIO::_1, PinNum::_26, {IOMUXC_ENET_RD0_GPIO1_IO26});
constexpr PinDef EspGpio10 = pin(GPIO::_1, PinNum::_27, {IOMUXC_ENET_RD1_GPIO1_IO27});
constexpr PinDef EspGpio11 = pin(GPIO::_1, PinNum::_28, {IOMUXC_ENET_RD2_GPIO1_IO28});

// The adapter's debug header J8: two spare GPIOs
constexpr PinDef Debug0 = pin(GPIO::_1, PinNum::_29, {IOMUXC_ENET_RD3_GPIO1_IO29});
constexpr PinDef Debug1 = pin(GPIO::_2, PinNum::_20, {IOMUXC_SD2_WP_GPIO2_IO20});

} // namespace MetaModule::P1Pins
