#pragma once
#include "util/colors.hh"

namespace MetaModule
{

// The panel's RGB button LEDs that the GUI lights (gui/knobset_button.hh): the simulator has none
struct PanelLEDs {
	void set_knobset(Color) {
	}
	void set_play(Color) {
	}
	void set_button(unsigned, Color) {
	}
};

} // namespace MetaModule
