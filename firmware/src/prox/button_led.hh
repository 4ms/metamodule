#pragma once
#include "conf/led_driver_conf.hh"
#include "core_intercom/shared_index.hh"
#include "util/colors.hh"

namespace MetaModule
{

// The panel's RGB button LEDs that the GUI lights (gui/knobset_button.hh). They're on LP5018 drivers on the M7's I2C:
// the GUI leaves their colors in the shared index, and the M7 sends them on (core_m7/panel_leds.hh).
struct PanelLEDs {
	void set_knobset(Color c) {
		set(KnobSetLed, c);
	}

	void set_play(Color c) {
		set(PlayLed, c);
	}

	// BUT1-8: 0-7
	void set_button(unsigned but, Color c) {
		if (but < 8)
			set(but, c);
	}

private:
	// ButtonLEDs::ButtonLeds order
	static constexpr unsigned KnobSetLed = 8;
	static constexpr unsigned PlayLed = 9;
	static_assert(ButtonLEDs::ButtonLeds.size() == SharedIndex::NumButtonLeds);

	static void set(unsigned led, Color c) {
		auto &rgb = shared_index().button_leds[led];

		// Too bright on p1: make them dimmer
		c = c.adjust({16, 16, 16});

		rgb[0] = c.red();
		rgb[1] = c.green();
		rgb[2] = c.blue();
	}
};

} // namespace MetaModule
