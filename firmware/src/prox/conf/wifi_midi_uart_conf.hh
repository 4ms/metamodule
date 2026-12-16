#pragma once
#include "conf/p1_pins.hh"
#include <cstdint>

namespace MetaModule
{

// DIN MIDI (the jack board's J12 in, J13 out), 31250 baud. p1: UART3 on its own pads (1.8V, level shifted by the
// adapter's U3/U4: DIN_MIDI_OUT, DIN_MIDI_IN). Not on the EVK.
struct MidiUartConf {
#ifdef PROX_EVK
	static constexpr uintptr_t base = 0; // none
#else
	static constexpr uintptr_t base = 0x30880000; // UART3
#endif
	static constexpr uint32_t baud = 31250;
	static constexpr mdrivlib::IomuxPad tx_pad{IOMUXC_UART3_TXD_UART3_TX};
	static constexpr mdrivlib::IomuxPad rx_pad{IOMUXC_UART3_RXD_UART3_RX};
};

// ESP32-C6 Wi-Fi module. p1: UART4 on the ECSPI2_MOSI (TX, to ESP_RXD0) and ECSPI2_SCLK (RX, from ESP_TXD0) pads.
// (UART4 is also the M7's debug UART on the EVK, on the UART4_TXD/RXD pads: src/core_m7/console.cc. Its RX input
// select can only take one pad.)
namespace Wifi
{
constexpr uintptr_t UartBase = 0x30A60000; // UART4
constexpr mdrivlib::IomuxPad UartTxPad{IOMUXC_ECSPI2_MOSI_UART4_TX};
constexpr mdrivlib::IomuxPad UartRxPad{IOMUXC_ECSPI2_SCLK_UART4_RX};
// ESP_ENABLE and ESP_BOOT: drive open drain (p1 has 10k pull-ups to the ESP's 3.3V)
constexpr mdrivlib::PinDef EnablePin = P1Pins::EspEnable;
constexpr mdrivlib::PinDef BootPin = P1Pins::EspBoot;
} // namespace Wifi

} // namespace MetaModule
