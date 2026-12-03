#pragma once
#include "core_a7/smp_api.hh"
#include "drivers/interrupt.hh"
#include "drivers/smp.hh"
#include "midi/midi_sync.hh"
#include "patch_play/patch_player.hh"
#include "ui.hh"

extern "C" int mm_try_lock_alloc_and_stdio();
extern "C" void mm_unlock_alloc_and_stdio();

namespace MetaModule
{

// Core 1 (the GUI core): reads the patch's GUI elements for the GUI when the audio asks, once a block
// (SMPCommand::ReadPatchGuiElements, an SGI): the text displays the GUI watches, and the watched params for MIDI
// feedback, and the param value string. MP1's AuxPlayer::read_patch_gui_elements() (core_a7/aux_core_player.hh), without the audio part: on
// prox, core 1 doesn't play modules (cores 2 and 3 do: audio_cores.hh).
struct GuiElementsReader {
	PatchPlayer &patch_player;
	Ui &ui;
	MidiSync midi_sync;

	// Call on core 1: the SGI is enabled on the core that registers it
	GuiElementsReader(PatchPlayer &patch_player, Ui &ui)
		: patch_player{patch_player}
		, ui{ui} {
		constexpr auto IRQn = mdrivlib::SMPControl::IRQn(SMPCommand::ReadPatchGuiElements);
		mdrivlib::InterruptManager::register_and_start_isr(IRQn, 2, 0, [this] { read_patch_gui_elements(); });
	}

	void read_patch_gui_elements() {
		if (mdrivlib::SMPControl::read<SMPRegister::RefreshPatchElements>() > 0)
			midi_sync.clear_last_values();

		// Module code here may allocate or printf, but this must never wait for a lock (see lock_aarch64.cc), so it
		// takes those locks up front. If one is busy, the GUI gets the data after the next audio block instead.
		if (ui.new_patch_data.load() == false && mm_try_lock_alloc_and_stdio()) {
			for (auto &d : ui.displays().watch_displays) {
				if (d.is_active()) {
					auto text = std::span<char>(d.text._data, d.text.capacity);
					auto sz = patch_player.get_display_text(d.module_id, d.light_id, text);
					if (sz)
						d.text._data[sz] = '\0';
				}
			}

			patch_player.read_param_value_string(ui.param_value_string());

			if (ui.midi_feedback_enabled()) {
				for (auto &p : patch_player.watched_params().active_watched_params()) {
					if (p.is_active()) {
						auto value = patch_player.get_param(p.module_id, p.param_id);
						auto map = MappedKnob{.panel_knob_id = p.panel_knob_id};

						if (map.is_midi_cc()) {
							midi_sync.sync_param_to_midi(value, p.midi_chan, map.cc_num());

						} else if (map.is_midi_notegate()) {
							midi_sync.sync_param_to_midi_notegate(value, p.midi_chan, map.notegate_num());

						} else if (p.panel_knob_id == MidiPitchWheelJack) {
							midi_sync.sync_param_to_midi_pitchwheel(value, p.midi_chan);
						}
					}
				}
			}

			mm_unlock_alloc_and_stdio();
			ui.new_patch_data.store(true, std::memory_order_release);
		}

		mdrivlib::SMPThread::signal_done();
	}
};

} // namespace MetaModule
