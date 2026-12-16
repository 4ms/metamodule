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
// The pro's panel: ER-TFT050-10 (ILI9881C, 720x1280 portrait, 4-lane MIPI DSI), the same as MP2's p1
// (mdrivlib's stm32mp2 drivers/panels/ili9881c.hh: the porches are its). Its init sequence is
// drivers/panel_ili9881c_init.hh.
// The pixel clock divides VIDEO_PLL1 (594MHz / 8 = 74.25MHz): 74.25MHz / (970 x 1316) = 58.2Hz. The DSI link runs at
// 74.25MHz x 24 / 4 = 445.5Mbps per lane (MP2 ran it at 450).
inline constexpr mdrivlib::DisplayTiming ScreenTiming{
	.pixel_clock_hz = 74'250'000,
	.hactive = 720,
	.hfront_porch = 190,
	.hsync_len = 20,
	.hback_porch = 40,
	.vactive = 1280,
	.vfront_porch = 20,
	.vsync_len = 4,
	.vback_porch = 12,
};
inline constexpr unsigned DsiLanes = 4;

// The panel's reset: held (low) at boot (board_pads.hh). Released this long before its first command (MP2: 120ms).
inline constexpr unsigned ScreenResetSettleMs = 120;

// SCREEN_RESET (low = reset) and SCREEN_LED_ENABLE (high = backlight on)
inline constexpr mdrivlib::PinDef ScreenResetPin = P1Pins::ScreenReset;
inline constexpr mdrivlib::PinDef ScreenBacklightPin = P1Pins::ScreenLedEnable;
#endif
} // namespace MetaModule
