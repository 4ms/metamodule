#pragma once
#include "conf/panel_conf.hh"
#include "conf/stream_conf.hh"
#include "encoder_clicks.hh"
#include "usb/usb_connection.hh"
#include "util/debouncer.hh"
#include "util/filter.hh"
#include "util/rotary_motion.hh"
#include "util/zip.hh"
#include <array>
#include <cmath>
#include <cstdint>

namespace MetaModule
{

// Bitfield: problems reading the jack sense GPIO expanders over I2C
struct JackSenseFault {
	enum : uint8_t {
		MainFailed = 1 << 0, // Main chip (or the whole bus) not responding: all jacks reported as patched
		ExtLost = 1 << 1,	 // Audio Expander stopped responding: its jacks are reported as patched
	};
};

// Panel buttons with a fixed job in the GUI (prox's NAV1-6, PLAY and KNOBSET). Platforms without them never press
// them.
enum class FunctionButton : uint8_t { Nav1, Nav2, Nav3, Nav4, Nav5, Nav6, Play, KnobSet };
inline constexpr unsigned NumFunctionButtons = 8;

// A catch-all of data shared between cores
// TODO: separate out into data that follows the same paths
struct MetaParams {

	// Controls -> GUI (via audio -> SyncParams)
	// TODO: could controls pass directly to GUI via SPSC queue?
	Toggler rotary_button;
	RotaryMotion rotary{};
	RotaryMotion rotary_pushed{};
	std::array<Toggler, PanelDef::NumMetaRgbButton> meta_buttons{};
	std::array<Toggler, NumFunctionButtons> function_buttons{};
	// The Control encoder (prox's CTLENC). Platforms without one never move it.
	Toggler ctl_encoder_button;
	RotaryMotion ctl_encoder{};

	// Audio -> GUI
	uint8_t audio_load = 0;
	int8_t audio_overruns = 0;
	uint32_t clipped_outs = 0; // bit n: panel output n clipped. Event: OR-accumulated, cleared by consumer

	// Controls -> Audio
	uint8_t midi_ports_connected = 0; //bitfield using Midi::Event::Port
	[[no_unique_address]] EncoderClicks<PanelDef::NumEncoders> encoder_clicks{};

	// Controls -> GUI (USB connection status: role + active class)
	UsbConnection usb_connection = UsbConnection::None;

	uint32_t button_exp_connected = 0; //bitmap
	uint32_t ext_buttons_high_events{};
	uint32_t ext_buttons_low_events{};

	// Controls -> Audio, Audio -> GUI (via ParamsState in SyncParams)
	uint32_t jack_senses{};

	// Controls -> GUI
	uint8_t jack_sense_faults = 0; // bitfield using JackSenseFault

	// Audio -> Controls
	uint16_t midi_poly_chans = 1;
	uint32_t sample_rate = 48000;
	bool midi_14bit_mode = false; // combine CC 0-31 (MSB) with CC 32-63 (LSB)

	// GUI -> GUI
	// TODO: move this to a PageManager object like gui_state
	RotaryMotion rotary_with_metabutton{};
	bool ignore_metabutton_release = false;

	MetaParams() {
		clear();
	}

	Toggler &function_button(FunctionButton but) {
		return function_buttons[static_cast<unsigned>(but)];
	}

	void clear() {
		for (auto &but : meta_buttons)
			but.reset();
		for (auto &but : function_buttons)
			but.reset();
		ctl_encoder_button.reset();
		ctl_encoder.motion = 0;
		ctl_encoder.abs_pos = 0;
		rotary_button.reset();
		rotary.motion = 0;
		rotary.abs_pos = 0;
		rotary_pushed.motion = 0;
		rotary_pushed.abs_pos = 0;
		audio_load = 0;
		audio_overruns = 0;
		clipped_outs = 0;
		jack_senses = 0;
		ext_buttons_high_events = 0;
		ext_buttons_low_events = 0;
		button_exp_connected = 0;
	}

	// For rotary motion: adds events in `that` to events in `this`, leaving `that` untouched
	// For buttons: moves events from `that` to `this`, removing them from `this`
	// Copies non-event signals (CV, audio)
	// Used with write_sync() (audio->syncparams)
	// this:syncparams.metaparams.update_with(that: audio.metaparams)
	void update_with(MetaParams &that) {
		for (auto [but, thatbut] : zip(meta_buttons, that.meta_buttons))
			but.transfer_events(thatbut);

		for (auto [but, thatbut] : zip(function_buttons, that.function_buttons))
			but.transfer_events(thatbut);
		ctl_encoder_button.transfer_events(that.ctl_encoder_button);
		ctl_encoder.add_motion(that.ctl_encoder);

		rotary_button.transfer_events(that.rotary_button);
		rotary.add_motion(that.rotary);
		rotary_pushed.add_motion(that.rotary_pushed);
		audio_load = that.audio_load;

		// add events to syncparams without clearing
		ext_buttons_low_events |= that.ext_buttons_low_events;
		ext_buttons_high_events |= that.ext_buttons_high_events;
		// audio already used the events, so clear them in `that`
		// But -- we don't need to do this? Because controls will clear them?
		that.ext_buttons_low_events = 0;
		that.ext_buttons_high_events = 0;

		button_exp_connected = that.button_exp_connected;

		audio_overruns = std::max(that.audio_overruns, audio_overruns);

		clipped_outs |= that.clipped_outs;
		that.clipped_outs = 0;

		midi_ports_connected = that.midi_ports_connected;

		usb_connection = that.usb_connection;

		midi_poly_chans = that.midi_poly_chans;

		jack_senses = that.jack_senses;

		jack_sense_faults = that.jack_sense_faults;
	}

	// For buttons: moves events from `that` to `this`, removing them from `this`
	// Moves rotary motion events from `that` to `this` (removing them from `that`, and adding them to existing events
	// in `this`
	// Copies non-event signals (CV, audio)
	// Used with read_sync() (syncparams->GUI)
	// this:ui.metaparams.transfer(that: syncparams.metaparams);
	void transfer(MetaParams &that) {
		for (auto [but, thatbut] : zip(meta_buttons, that.meta_buttons))
			but.transfer_events(thatbut);

		for (auto [but, thatbut] : zip(function_buttons, that.function_buttons))
			but.transfer_events(thatbut);
		ctl_encoder_button.transfer_events(that.ctl_encoder_button);
		ctl_encoder.transfer_motion(that.ctl_encoder);

		rotary_button.transfer_events(that.rotary_button);
		rotary.transfer_motion(that.rotary);
		rotary_pushed.transfer_motion(that.rotary_pushed);
		audio_load = that.audio_load;

		// add events to GUI
		ext_buttons_low_events |= that.ext_buttons_low_events;
		ext_buttons_high_events |= that.ext_buttons_high_events;
		// Clear from sync params, GUI consumes them
		that.ext_buttons_low_events = 0;
		that.ext_buttons_high_events = 0;

		button_exp_connected = that.button_exp_connected;

		// transfer
		if (that.audio_overruns > 0) {
			audio_overruns = that.audio_overruns;
			that.audio_overruns = 0;
		} else if (audio_overruns > 0)
			audio_overruns--;

		clipped_outs |= that.clipped_outs;
		that.clipped_outs = 0;

		midi_ports_connected = that.midi_ports_connected;

		usb_connection = that.usb_connection;

		midi_poly_chans = that.midi_poly_chans;

		jack_senses = that.jack_senses;

		jack_sense_faults = that.jack_sense_faults;
	}
};

} // namespace MetaModule
