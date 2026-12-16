#pragma once
#include "conf/p1_pins.hh"

namespace MetaModule::Headphone
{
// HP_SENSE: input, needs the pad's pull-up; high = headphones plugged in
constexpr mdrivlib::PinDef SensePin = P1Pins::HpSense;
// HP_SHUTDOWN: low = amp on
constexpr mdrivlib::PinDef ShutdownPin = P1Pins::HpShutdown;
} // namespace MetaModule::Headphone
