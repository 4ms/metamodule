#pragma once
#include "conf/p1_pins.hh"
#include "drivers/display_timing.hh"

namespace MetaModule
{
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
} // namespace MetaModule
