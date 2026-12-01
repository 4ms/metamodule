#pragma once
#include "drivers/pin.hh"
#include <cstdint>

namespace MetaModule
{

// DIN MIDI (the jack board's J12 in, J13 out), 31250 baud.
// TODO(p1): which UART and pads.
struct MidiUartConf {
	static constexpr uintptr_t base = 0; // none yet
	static constexpr uint32_t baud = 31250;
};

// ESP32-C6 Wi-Fi module. TODO(p1): UART and pads, and EN/BOOT/GPIO pins.
namespace Wifi
{
constexpr mdrivlib::PinDef EnablePin{};
constexpr mdrivlib::PinDef BootPin{};
} // namespace Wifi

} // namespace MetaModule
