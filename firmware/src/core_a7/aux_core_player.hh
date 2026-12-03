#pragma once
#include "core_a7/smp_api.hh"
#include "drivers/cycle_counter.hh"
#include "drivers/interrupt.hh"
#include "drivers/smp.hh"
#include "gui/ui.hh"
#include "midi/midi_sync.hh"
#include "patch_play/patch_player.hh"
#include "util/fixed_vector.hh"
#include <atomic>

// system/lock.cc
extern "C" int mm_try_lock_alloc_and_stdio();
extern "C" void mm_unlock_alloc_and_stdio();

namespace MetaModule
{

struct AuxPlayer {
	PatchPlayer &patch_player;
	Ui &ui;

	FixedVector<unsigned, 64> module_ids;

	mdrivlib::CycleCounter module_time;

	// MIDI sync instance
	MidiSync midi_sync;

	AuxPlayer(PatchPlayer &patch_player, Ui &ui)
		: patch_player{patch_player}
		, ui{ui} {
		using namespace mdrivlib;

		constexpr auto NewModuleListIRQn = SMPControl::IRQn(SMPCommand::NewModuleList);
		InterruptManager::register_and_start_isr(NewModuleListIRQn, 0, 0, [this]() { assign_module_list(); });

		constexpr auto PlayModuleListIRQn = SMPControl::IRQn(SMPCommand::PlayModuleList);
		InterruptManager::register_and_start_isr(PlayModuleListIRQn, 1, 0, [this]() { play_modules(); });

		constexpr auto ProcessCablesIRQn = SMPControl::IRQn(SMPCommand::ProcessCables);
		InterruptManager::register_and_start_isr(ProcessCablesIRQn, 1, 0, [this]() { process_cables(); });

		constexpr auto ReadPatchLightsIRQn = SMPControl::IRQn(SMPCommand::ReadPatchGuiElements);
		InterruptManager::register_and_start_isr(ReadPatchLightsIRQn, 2, 0, [this]() { read_patch_gui_elements(); });
	}

	void play_modules() {
		if (patch_player.live_load.detailed()) {
			// Chained per-module timing: one counter read marks both the end of
			// one module and the start of the next
			uint32_t total_ticks = 0;
			module_time.start_measurement();
			for (auto module_i : module_ids) {
				patch_player.step_module(module_i);

				module_time.start_measurement();
				auto ticks = module_time.get_last_period_raw();
				patch_player.live_load.tally_module(module_i, ticks);
				total_ticks += ticks;
			}
			patch_player.live_load.tally_core2_modules(total_ticks);

		} else {
			module_time.start_simple_measurement();
			for (auto module_i : module_ids) {
				patch_player.step_module(module_i);
			}
			patch_player.live_load.tally_core2_modules(module_time.stop_simple_measurement());
		}

		module_time.start_simple_measurement();
		patch_player.process_outputs_samecore<1>();
		patch_player.live_load.tally_core2_cables(module_time.stop_simple_measurement());

		mdrivlib::SMPThread::signal_done();
	}

	void process_cables() {
		module_time.start_simple_measurement();
		patch_player.process_outputs_diffcore<1>();
		patch_player.process_summed_inputs<1>();
		patch_player.live_load.tally_core2_cables(module_time.stop_simple_measurement());

		mdrivlib::SMPThread::signal_done();
	}

	void assign_module_list() {
		using namespace mdrivlib;

		module_ids.clear();

		auto num_modules = SMPControl::read<SMPRegister::NumModulesInPatch>();

		if (num_modules < module_ids.max_size()) {
			for (auto i = 0u; i < num_modules; i++) {
				auto id = SMPControl::read(i + 2);
				module_ids.push_back(id);
			}

		} else
			pr_err("Error: %u modules requested to run on core 2, max is %z\n", num_modules, module_ids.size());

		midi_sync.clear_last_values();

		SMPThread::signal_done();
	}

	void read_patch_gui_elements() {

		if (mdrivlib::SMPControl::read<SMPRegister::RefreshPatchElements>() > 0) {
			midi_sync.clear_last_values();
		}

		// Module code here may allocate or printf, but this must never wait for a lock (see lock.cc), so it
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
