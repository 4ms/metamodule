#pragma once
#include "drivers/gpio_expander.hh"
#include "conf/p1_pins.hh"

namespace MetaModule::JackSense
{
// The jack board's TCA9555 (U1212), on the codec's bus, as on the pro
const mdrivlib::GPIO_expander_conf gpio_expander_conf = {
	.addr = 0x20, // A0=A1=A2=GND
	.config = mdrivlib::GPIO_expander_conf::AllInputs(),
};

// JACKBRD_INT (open drain, active low: needs the pad's pull-up)
constexpr mdrivlib::PinDef IntPin = P1Pins::JackBoardInt;
} // namespace MetaModule::JackSense
