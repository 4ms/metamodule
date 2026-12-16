#pragma once
#include "conf/p1_pins.hh"
#include "drivers/display_timing.hh"

namespace MetaModule
{
#ifdef PROX_EVK
// The EVK: its MIPI DSI connector (J801), through NXP's DSI to HDMI adapter (ADV7535), to an HDMI monitor: 1080p60, on
// 4 DSI lanes, as Linux and U-Boot drive it. (720p on 4 lanes doesn't work: the ADV7533/7535 needs pixel clocks above
// ~80MHz with 4 lanes. Older Linux drivers dropped to 3 lanes for those.) The bridge is set up over I2C2, by the M7
// (core_m7/main.cc).
inline constexpr mdrivlib::DisplayTiming ScreenTiming = mdrivlib::Timing_1920x1080_60;
inline constexpr unsigned DsiLanes = 4;
#else
// The pro's panel: ER-TFT050-10 (ILI9881C, 720x1280, 4-lane MIPI DSI), the same on prox.
// TODO(p1): its timing, and its DCS init sequence (MP2: core_a35's panel init)
inline constexpr unsigned DsiLanes = 4;

// SCREEN_RESET (low = reset) and SCREEN_LED_ENABLE (high = backlight on)
inline constexpr mdrivlib::PinDef ScreenResetPin = P1Pins::ScreenReset;
inline constexpr mdrivlib::PinDef ScreenBacklightPin = P1Pins::ScreenLedEnable;
#endif
} // namespace MetaModule
