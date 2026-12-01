#pragma once

namespace MetaModule
{
// The i.MX8MN's USB OTG1 controller (ChipIdea, with its own PHY): its interrupt on the M7 (NVIC), USB1 = 40
constexpr inline unsigned UsbIRQn = 40;
} // namespace MetaModule
