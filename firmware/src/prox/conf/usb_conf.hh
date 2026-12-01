#pragma once
#include "drivers/stm32xx.h"

namespace MetaModule
{
// The i.MX8MN's USB OTG1 controller (ChipIdea, with its own PHY): its interrupt (host and device), on the M7
constexpr inline IRQn_Type UsbIRQn = USB1_IRQn;
} // namespace MetaModule
