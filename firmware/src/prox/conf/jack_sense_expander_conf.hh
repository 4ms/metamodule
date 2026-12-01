#pragma once
#include "drivers/gpio_expander.hh"
#include "drivers/pin.hh"

namespace MetaModule::JackSense
{
// The jack board's TCA9555 (U1212), on the codec's bus, as on the pro
const mdrivlib::GPIO_expander_conf gpio_expander_conf = {
	.addr = 0x20, // A0=A1=A2=GND
	.config = mdrivlib::GPIO_expander_conf::AllInputs(),
};

// TODO(p1): JACKBRD_INT
constexpr mdrivlib::PinDef IntPin{};
} // namespace MetaModule::JackSense
