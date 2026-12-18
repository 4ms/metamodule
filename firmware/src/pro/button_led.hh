#pragma once
#include "util/colors.hh"

// FIXME: MP1's knobset button LED is PWM'd from TIM1 (src/medium/button_led.hh). The pro's
// button LEDs are on LP5018 drivers over I2C (conf/led_driver_conf.hh). Until that's ported, the
// buttons don't light up. (prox does it: src/prox/button_led.hh)

namespace MetaModule
{

// The panel's RGB button LEDs that the GUI lights (gui/knobset_button.hh)
struct PanelLEDs {
	void set_knobset(Color) {
	}
	void set_play(Color) {
	}
	void set_button(unsigned, Color) {
	}
};

} // namespace MetaModule
