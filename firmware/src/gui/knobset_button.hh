#pragma once
#include "button_led.hh"
#include <array>
#include <cstdint>
#include <optional>

namespace MetaModule
{

// The panel's button LEDs, as the GUI lights them. Each platform's PanelLEDs (button_led.hh) lights the ones it has:
// MP1 has only KnobSet's.
// - KnobSet: the active knob set's color
// - Play: green while the patch plays, flashing green while it's paused, off with no patch
// - BUT1-8: while KnobSet is held, the active knob set's button, in its color
struct ButtonLight {
	enum class PlayState { NoPatch, Playing, Paused };

	struct Colors {
		static constexpr Color off = Color(0, 0, 0);
		static constexpr Color black = Color(0, 0, 0);
		static constexpr Color grey = Color(92, 49, 72);
		static constexpr Color white = Color(255, 145, 218);

		static constexpr Color red = Color(188, 0, 0);
		static constexpr Color orange = Color(188, 37, 0);
		static constexpr Color yellow = Color(155, 91, 0);
		static constexpr Color green = Color(0, 131, 0);
		static constexpr Color cyan = Color(0, 130, 130);
		static constexpr Color blue = Color(0, 0, 175);
		static constexpr Color purple = Color(80, 0, 170);

		static constexpr Color magenta = Color(200, 0, 200);
		static constexpr Color pink = Color(255, 20, 100);
		static constexpr Color pale_pink = Color(255, 34, 122);
	};

	static constexpr std::array<Color, 8> KnobSetColors{
		Colors::white,
		Colors::red,
		Colors::orange,
		Colors::yellow,
		Colors::green,
		Colors::cyan,
		Colors::blue,
		Colors::purple,
	};

	void display_knobset(unsigned knobset_id) {
		if (knobset_id < KnobSetColors.size()) {
			leds.set_knobset(KnobSetColors[knobset_id]);
			displayed_knobset = knobset_id;
		}
	}

	unsigned display_knobset() {
		return displayed_knobset;
	}

	// Every GUI update
	void update(PlayState play, bool knobset_held, uint32_t now_ms) {
		bool play_on = play == PlayState::Playing || (play == PlayState::Paused && (now_ms / PausedFlashMs) % 2 == 0);
		if (play_on != play_lit) {
			leds.set_play(play_on ? Colors::green : Colors::off);
			play_lit = play_on;
		}

		std::optional<unsigned> button = knobset_held ? std::optional{displayed_knobset} : std::nullopt;
		if (first_update || button != lit_button) {
			for (unsigned i = 0; i < NumButtons; i++)
				leds.set_button(i, (button == i) ? KnobSetColors[i] : Colors::off);
			lit_button = button;
			first_update = false;
		}
	}

	void debug(float r, float g, float b) {
		leds.set_knobset(Color(255.f * r, 255.f * g, 255.f * b));
	}

private:
	static constexpr unsigned NumButtons = 8;
	static constexpr uint32_t PausedFlashMs = 400;

	PanelLEDs leds;
	unsigned displayed_knobset = 0;
	std::optional<bool> play_lit;
	std::optional<unsigned> lit_button;
	bool first_update = true;
};

} // namespace MetaModule
