#pragma once
#include "drivers/pin.hh"

namespace MetaModule::Headphone
{
// TODO(p1): HP_SENSE (input, needs the pull-up; high = headphones plugged in) and HP_SHUTDOWN (low = amp on).
// Not on the EVK.
constexpr mdrivlib::PinDef SensePin{};
constexpr mdrivlib::PinDef ShutdownPin{};
} // namespace MetaModule::Headphone
