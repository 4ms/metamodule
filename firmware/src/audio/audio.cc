#include "audio/audio.hh"
#include "calibrate/calibration_data_reader.hh"
#include "conf/audio_expander_conf.hh"
#include "conf/hsem_conf.hh"
#include "conf/jack_sense_conf.hh"
#include "conf/panel_conf.hh"
#include "debug.hh"
#include "drivers/hsem.hh"
#include "expanders.hh"
#include "midi/midi_router.hh"
#include "param_block.hh"
#include "patch_play/patch_mods.hh"
#include "patch_play/patch_player.hh"
#include "patch_play/patch_playloader.hh"
#include "sync_params.hh"
#include "user_settings/audio_settings.hh"
#include "util/countzip.hh"
#include "util/zip.hh"
#include <cstring>

namespace MetaModule
{

using namespace mdrivlib;

AudioStream::AudioStream(PatchPlayer &patchplayer,
						 AudioInBlock &audio_in_block,
						 AudioOutBlock &audio_out_block,
						 SyncParams &sync_p,
						 PatchPlayLoader &patchloader,
						 DoubleBufParamBlock &pblk,
						 PatchModQueue &patch_mod_queue)
	: sync_params{sync_p}
	, patch_loader{patchloader}
	, param_blocks{pblk}
	, patch_mod_queue{patch_mod_queue}
	, audio_in_block{audio_in_block}
	, audio_out_block{audio_out_block}
	, player{patchplayer}
	, midi{patchplayer, sync_params}
	, codec_{Hardware::codec}
	, codec_ext_{Hardware::codec_ext}
	, sample_rate_{AudioSettings::DefaultSampleRate}
	, block_size_{AudioSettings::DefaultBlockSize}
	, audio_period_{calc_audio_period()} {

	if (codec_.init() == CodecT::CODEC_NO_ERR)
		pr_info("Codec initialized\n");
	else
		pr_info("ERROR: No codec detected\n");

	set_block_spans();

	codec_.set_tx_buffer(audio_blocks[0].out_codec, block_size_);
	codec_.set_rx_buffer(audio_blocks[0].in_codec, block_size_);

	if (codec_ext_.init() == CodecT::CODEC_NO_ERR) {
		ext_audio_connected = true;
		Expanders::ext_audio_found(true);
		codec_ext_.set_tx_buffer(audio_blocks[0].out_ext_codec, block_size_);
		codec_ext_.set_rx_buffer(audio_blocks[0].in_ext_codec, block_size_);

		ext_cal.reset_to_default();
		if (!CalibrationDataReader::read_calibration(&ext_cal, Hardware::codec_ext_memory, 0)) {
			ext_cal.reset_to_default();
			Hardware::codec_ext_memory.write(ext_cal);
		}
		ext_cal_stash = ext_cal;

		pr_info("Audio Expander detected\n");
		ext_cal.print_calibration();
	} else {
		ext_audio_connected = false;
		Expanders::ext_audio_found(false);
		pr_info("No Audio Expander detected\n");
	}

	cal.reset_to_default();
	cal_stash.reset_to_default();
	std::ranges::fill(calibrated_0v, 0);
	std::ranges::fill(ext_calibrated_0v, 0);

	auto audio_callback = [this]<unsigned block>() {
		Debug::Pin0::high();

		load_measure.start_simple_measurement();
		{

			HWSemaphore<block == 0 ? ParamsBuf1Lock : ParamsBuf2Lock>::lock();
			HWSemaphore<block == 0 ? ParamsBuf2Lock : ParamsBuf1Lock>::unlock();

			auto &params = cache_params(block);

			cur_block = block;

			bool did_process = !overrun_handler.is_retrying();
			if (did_process) {

				handle_fade_inout();

				if (patch_loader.is_playing()) {
					process(audio_blocks[1 - block], params);
				} else {
					process_nopatch(audio_blocks[1 - block], params);
				}
			}

			return_cached_params(block);

			// 3.5us w/both MIDIs
			sync_params.write_sync(param_state, param_blocks[block].metaparams);
			param_state.reset_change_flags();

			auto tm = load_measure.stop_simple_measurement();
			auto duty = float(tm) / audio_period_;

			// Blocks where processing was skipped (overrun retry) would dilute
			// the measurements with near-zero samples, so they don't count
			if (did_process) {
				if (patch_loader.is_playing())
					player.live_load.finish_block(tm, audio_period_, player.num_modules);

				if (load_lpf == 0)
					load_lpf = duty;
				else
					load_lpf += (duty - load_lpf) * 0.05f;

				param_blocks[block].metaparams.audio_load = static_cast<uint8_t>(load_lpf * 100.f);
			}

			if (duty > 0.985f) {
				player.live_load.tally_overrun();
				overrun_handler.start_retrying();
				param_blocks[block].metaparams.audio_overruns = 10;
			} else
				param_blocks[block].metaparams.audio_overruns = 0;
		}

		Debug::Pin0::low();
		update_audio_settings();
	};

	codec_.set_callbacks([audio_callback]() { audio_callback.operator()<0>(); },
						 [audio_callback]() { audio_callback.operator()<1>(); });
	load_measure.init();

	for (auto &s : param_state.smoothed_ins)
		s.set_size(block_size_ / GuiJackDecimation);
}

void AudioStream::start() {
	if (ext_audio_connected)
		codec_ext_.start();
	codec_.start();
}

// Called from main context: stop audio if we have too many overruns
void AudioStream::handle_overruns() {
	if (overrun_handler.is_retrying()) {
		if (!overrun_handler.handle())
			patch_loader.notify_audio_overrun();

		overrun_handler.reset();
	}
}

AudioConf::SampleT AudioStream::get_audio_output(int output_id) {
	float output_volts = player.get_panel_output(output_id) * output_fade_amt;
	int32_t val = cal.out_cal[output_id].adjust(output_volts);
	int32_t sat = MathTools::signed_saturate(val, 24);
	if (sat != val)
		local_params.metaparams.clipped_outs |= 1u << output_id;
	return sat;
}

AudioConf::SampleT AudioStream::get_ext_audio_output(int output_id) {
	output_id = AudioExpander::out_order[output_id];
	unsigned panel_out = output_id + PanelDef::NumAudioOut;
	float output_volts = player.get_panel_output(panel_out) * output_fade_amt;
	int32_t val = ext_cal.out_cal[output_id].adjust(output_volts);
	int32_t sat = MathTools::signed_saturate(val, 24);
	if (sat != val)
		local_params.metaparams.clipped_outs |= 1u << panel_out;
	return sat;
}

// 0V, calibrated
AudioConf::SampleT AudioStream::get_silent_audio_output(int output_id) {
	return calibrated_0v[output_id];
}

AudioConf::SampleT AudioStream::get_silent_ext_audio_output(int output_id) {
	output_id = AudioExpander::out_order[output_id];
	return ext_calibrated_0v[output_id];
}

void AudioStream::handle_fade_inout() {
	if (patch_loader.should_fade_down_audio()) {
		output_fade_delta = -1.f / (sample_rate_ * 0.02f);
		if (output_fade_amt <= 0.f) {
			output_fade_amt = 0.f;
			output_fade_delta = 0.f;
			patch_loader.notify_audio_is_muted();
		}

	} else if (patch_loader.should_fade_up_audio()) {
		patch_loader.notify_audio_not_muted();

		if (patch_loader.audio_silenced()) {
			// Rebalance trials: process and measure normally but keep the outputs silent
			output_fade_amt = 0.f;
			output_fade_delta = 0.f;
			return;
		}

		output_fade_delta = 1.f / (sample_rate_ * 0.02f);
		if (output_fade_amt >= 1.f) {
			output_fade_amt = 1.f;
			output_fade_delta = 0.f;
			patch_loader.notify_audio_done_starting();
			handle_patch_just_loaded();
		}
	}
}

void AudioStream::handle_patch_just_loaded() {
	// Reset the plug detects
	// this ensures any patched jacks will be detected as a new event
	// and will propagate to the patch player
	for (auto &p : plug_detects)
		p.reset();
	for (auto &p : ext_plug_detects)
		p.reset();

	midi.last_connected = false;
}

void AudioStream::process(CombinedAudioBlock &audio_block, ParamBlock &param_block) {
	player.sync();
	handle_patch_mod_queue();

	// Update patch from knobs that moved while the patch was stopped.
	// This allows user to adjust knobs to "fix" a patch that stopped due to overruns.
	// v2.3.1 and earlier firmware did NOT update the patch's mappings with knobs that
	// moved while the patch was paused, but it's unclear which way is the expected
	// behavior.
	if (knobs_moved_while_stopped) {
		for (auto i = 0u; i < param_state.knobs.size(); i++) {
			if (knobs_moved_while_stopped & (1u << i))
				player.set_panel_param(i, param_state.knobs[i].val);
		}
		knobs_moved_while_stopped = 0;
	}

	param_block.metaparams.midi_poly_chans = player.get_midi_poly_num();
	param_block.metaparams.midi_14bit_mode = patch_loader.is_midi_14bit_enabled();

	// Button Expander: block events if Back or KnobSet is held down (the GUI uses them to change knob sets)
	if (param_block.metaparams.button_exp_connected != 0 && !param_block.metaparams.meta_buttons[0].is_pressed() &&
		!param_block.metaparams.function_button(FunctionButton::KnobSet).is_pressed())
	{
		handle_button_events(param_block.metaparams.ext_buttons_high_events, 1.f);
		handle_button_events(param_block.metaparams.ext_buttons_low_events, 0.f);
	}

	panel_encoders.process(param_block.metaparams.encoder_clicks, block_size_, sample_rate_, player, param_state);

	// Input jacks that are plugged in and used by the patch
	auto const used_ins = player.used_input_jacks();
	auto const active_ins = used_ins & param_state.jack_senses;

	// Output jacks that are mapped
	auto const used_outs = player.used_output_jacks();

	auto const knobs_mapped = player.has_knob_maps();

	auto const midi_every_frame = player.patch_uses_midi() || MidiRouter::has_patch_subscribers();

	for (auto idx = 0u; auto const &in : audio_block.in_codec) {
		frame_measure.start_simple_measurement();

		auto &out = audio_block.out_codec[idx];
		auto &params = param_block.params[idx];
		auto &ext_out = audio_block.out_ext_codec[idx];
		auto const &ext_in = audio_block.in_ext_codec[idx];

		// Smoothed input levels are control/display-rate
		bool do_gui_jacks = (idx % GuiJackDecimation) == 0;

		// Audio inputs
		if (active_ins) {
			for (auto [panel_jack_i, inchan] : zip(audio_in_order, in.chan)) {

				// Skip unpatched jacks and jacks the patch doesn't use
				if (!jack_is_patched(active_ins, panel_jack_i))
					continue;

				float calibrated_input = cal.in_cal[panel_jack_i].adjust(AudioInFrame::sign_extend(inchan));

				player.set_panel_input(panel_jack_i, calibrated_input);

				// Send smoothed sigals to other core
				if (do_gui_jacks)
					param_state.smoothed_ins[panel_jack_i].add_val(calibrated_input);
			}

			if (ext_audio_connected) {
				for (auto [exp_panel_jack_i, inchan] : zip(AudioExpander::in_order, ext_in.chan)) {

					// Skip unpatched jacks and jacks the patch doesn't use
					if (!AudioExpander::jack_is_patched(active_ins, exp_panel_jack_i))
						continue;

					float calibrated_input = ext_cal.in_cal[exp_panel_jack_i].adjust(AudioInFrame::sign_extend(inchan));

					auto panel_jack_i = AudioExpander::exp_to_panel_input(exp_panel_jack_i); //0..5 => 8..13
					player.set_panel_input(panel_jack_i, calibrated_input);

					// Smoothed ins skips the gate inputs, so subtract those from the index: 8..13 => 6..11
					if (do_gui_jacks) {
						auto smooth_idx = panel_jack_i - PanelDef::NumGateIn;
						param_state.smoothed_ins[smooth_idx].add_val(calibrated_input);
					}
				}
			}
		}

		// Gate inputs
		for (auto [i, sync_gatein] : enumerate(param_state.gate_ins)) {
			if (!jack_is_patched(used_ins, i + FirstGateInput))
				continue;

			bool gate =
				jack_is_patched(param_state.jack_senses, i + FirstGateInput) ? ((params.gate_ins >> i) & 1) : false;

			sync_gatein.register_state(gate);

			if (sync_gatein.just_went_low())
				player.set_panel_input(i + FirstGateInput, 0.f);
			else if (sync_gatein.just_went_high())
				player.set_panel_input(i + FirstGateInput, 8.f);
		}

		// update GUI knobs once per block if nothing is mapped
		if (knobs_mapped || idx == 0) {
			for (auto [i, knob_val, knob_state] : countzip(params.knobs, param_state.knobs)) {
				if (knob_state.store_changed(knob_val))
					player.set_panel_param(i, knob_val);
			}
		}

		// MIDI
		MidiMessage msg = MidiMessage{};
		uint8_t midi_port = 0;

		bool const do_midi = midi_every_frame || idx == 0 || params.midi_event.type != Midi::Event::Type::None;

		// Process MIDI stream at block rate to drain stale outgong messages and handle disconnect event
		if ((param_block.metaparams.midi_ports_connected || midi.last_connected || idx == 0) && do_midi) {
			midi_measure.start_simple_measurement();

			msg = params.raw_msg;
			midi_port = params.midi_port;

			midi.process(param_block.metaparams.midi_ports_connected,
						 params.midi_event,
						 param_block.metaparams.midi_poly_chans,
						 &msg,
						 &midi_port);

			player.live_load.tally_midi_stream(midi_measure.stop_simple_measurement());
		}

		param_blocks[cur_block].params[idx].raw_msg = msg;
		param_blocks[cur_block].params[idx].midi_port = midi_port;

		// Run each module
		player.update_patch();

		// Get outputs from modules
		output_fade_amt += output_fade_delta;

		// Using a constexpr panel_out_of_codec_chan(chan) for MP1 results in a tiny overhead
		if constexpr (codec_outs_match_panel_order) {
			for (auto [i, outchan] : countzip(out.chan)) {
				bool used = jack_is_patched(used_outs, i + PanelDef::NumUserFacingInJacks);
				outchan = used ? get_audio_output(i) : get_silent_audio_output(i);
			}
		} else {
			for (auto [chan, outchan] : countzip(out.chan)) {
				auto i = panel_out_of_codec_chan(chan);
				bool used = jack_is_patched(used_outs, i + PanelDef::NumUserFacingInJacks);
				outchan = used ? get_audio_output(i) : get_silent_audio_output(i);
			}
		}

		// Ext audio modules:
		if (ext_audio_connected) {
			for (auto [i, extoutchan] : countzip(ext_out.chan)) {
				bool used =
					AudioExpander::jack_is_patched(used_outs, AudioExpander::out_order[i] + AudioExpander::NumInJacks);
				extoutchan = used ? get_ext_audio_output(i) : get_silent_ext_audio_output(i);
			}
		}

		player.live_load.tally_frame(frame_measure.stop_simple_measurement());

		idx++;
	}

	player.trigger_reading_gui_elements();
	propagate_sense_pins(param_block.metaparams.jack_senses);
}

void AudioStream::process_nopatch(CombinedAudioBlock &audio_block, ParamBlock &param_block) {
	player.sync();
	handle_patch_mod_queue();

	param_state.jack_senses = param_block.metaparams.jack_senses;

	panel_encoders.mark_moved(param_block.metaparams.encoder_clicks, block_size_, sample_rate_, param_state);

	for (auto idx = 0u; auto const &in : audio_block.in_codec) {
		auto &out = audio_block.out_codec[idx];
		auto &ext_out = audio_block.out_ext_codec[idx];
		auto const &ext_in = audio_block.in_ext_codec[idx];
		auto &params = param_block.params[idx];

		bool do_params = (idx % GuiJackDecimation) == 0;

		// Set metaparams.ins with input signals
		if (do_params) {
			for (auto [panel_jack_i, inchan] : zip(audio_in_order, in.chan)) {
				float scaled_input = jack_is_patched(param_state.jack_senses, panel_jack_i) ?
										 cal.in_cal[panel_jack_i].adjust(AudioInFrame::sign_extend(inchan)) :
										 0;
				param_state.smoothed_ins[panel_jack_i].add_val(scaled_input);
			}

			if (ext_audio_connected) {
				for (auto [exp_panel_jack_i, inchan] : zip(AudioExpander::in_order, ext_in.chan)) {
					// Skip unpatched jacks
					if (!AudioExpander::jack_is_patched(param_state.jack_senses, exp_panel_jack_i))
						continue;

					float calibrated_input = ext_cal.in_cal[exp_panel_jack_i].adjust(AudioInFrame::sign_extend(inchan));

					auto panel_jack_i = AudioExpander::exp_to_panel_input(exp_panel_jack_i); //0..5 => 8..13

					// Smoothed ins skips the gate inputs, so subtract those from the index: 8..13 => 6..11
					auto smooth_idx = panel_jack_i - PanelDef::NumGateIn;
					param_state.smoothed_ins[smooth_idx].add_val(calibrated_input);
				}
			}
		}

		// Reset the knob-moved flags when loading a new patch
		if (patch_loader.is_loading_patch())
			knobs_moved_while_stopped = 0;

		// Pass Knob values to catchup manager
		for (auto [i, knob_val, knob_state] : countzip(params.knobs, param_state.knobs)) {
			if (knob_state.store_changed(knob_val)) {
				player.set_panel_param_no_play(i, knob_val);

				// Mark knob as moved so that when we re-start audio, the new position can be re-applied
				knobs_moved_while_stopped |= (1u << i);
			}
		}

		// MIDI: consume the incoming message and write back to the shared param block
		MidiMessage msg = params.raw_msg;
		uint8_t midi_port = params.midi_port;

		midi.process(param_block.metaparams.midi_ports_connected,
					 params.midi_event,
					 param_block.metaparams.midi_poly_chans,
					 &msg,
					 &midi_port);

		param_blocks[cur_block].params[idx].raw_msg = msg;
		param_blocks[cur_block].params[idx].midi_port = midi_port;

		for (auto &outchan : out.chan)
			outchan = 0;

		for (auto &extoutchan : ext_out.chan)
			extoutchan = 0;

		idx++;
	}

	player.trigger_reading_gui_elements();
}

void AudioStream::handle_button_events(uint32_t event_bitmask, float param_val) {
	unsigned i = 0;
	while (event_bitmask) {
		if (event_bitmask & 0b1) {
			player.set_panel_param(i + FirstButton, param_val);
		}
		event_bitmask >>= 1;
		i++;
	}
}

void AudioStream::propagate_sense_pins(uint32_t jack_senses) {
	for (unsigned i = 0; auto &plug_detect : plug_detects) {
		bool sense = jack_is_patched(jack_senses, i);

		plug_detect.update(sense);

		if (plug_detect.changed()) {
			if (i < PanelDef::NumUserFacingInJacks)
				player.set_input_jack_patched_status(i, sense);
			else
				player.set_output_jack_patched_status(i - PanelDef::NumUserFacingInJacks, sense);
		}
		i++;
	}

	if (ext_audio_connected) {
		for (unsigned i = 0; auto &plug_detect : ext_plug_detects) {
			bool sense = AudioExpander::jack_is_patched(jack_senses, i);

			plug_detect.update(sense);

			if (plug_detect.changed()) {
				if (i < AudioExpander::NumInJacks) {
					auto panel_in_jack = AudioExpander::exp_to_panel_input(i);
					player.set_input_jack_patched_status(panel_in_jack, sense);
				} else {
					auto panel_out_jack = AudioExpander::exp_to_panel_output(i - AudioExpander::NumInJacks);
					player.set_output_jack_patched_status(panel_out_jack, sense);
				}
			}
			i++;
		}
	}

	param_state.jack_senses = jack_senses;
}

void AudioStream::handle_patch_mod_queue() {
	if (player.is_loaded) {
		std::optional<bool> new_cal_state = std::nullopt;

		handle_patch_mods(patch_mod_queue, player, {&cal_stash, &ext_cal_stash}, new_cal_state);

		if (new_cal_state.has_value() && *new_cal_state == true)
			re_enable_calibration();

		else if (new_cal_state == false)
			disable_calibration();
	}
}

void AudioStream::disable_calibration() {
	// Stash existing cal so we can restore it later
	cal_stash = cal;
	cal.reset_to_default();

	ext_cal_stash = ext_cal;
	ext_cal.reset_to_default();

	update_calibrated_0v();

	// pr_dbg("Using default cal and ext_cal:\n");
	// 	ext_cal.print_calibration();
}

void AudioStream::re_enable_calibration() {
	cal = cal_stash;
	ext_cal = ext_cal_stash;

	update_calibrated_0v();

	// pr_dbg("Re-enable cal=\n");
	// cal.print_calibration();
	// pr_dbg("Re-enable ext_cal=\n");
	// ext_cal.print_calibration();
}

void AudioStream::set_calibration(CalData const &caldata) {
	cal = caldata;
	cal_stash = caldata;

	update_calibrated_0v();
}

void AudioStream::update_calibrated_0v() {
	for (auto i = 0u; i < cal.out_cal.size(); i++)
		calibrated_0v[i] = MathTools::signed_saturate(cal.out_cal[i].adjust(0.f), 24);
	for (auto i = 0u; i < ext_cal.out_cal.size(); i++)
		ext_calibrated_0v[i] = MathTools::signed_saturate(ext_cal.out_cal[i].adjust(0.f), 24);
}

uint32_t AudioStream::get_audio_errors() {
	return codec_.get_sai_errors();
}

// It's measurably faster to copy params into cacheable ram
ParamBlock &AudioStream::cache_params(unsigned block) {
	local_params.metaparams.midi_ports_connected = param_blocks[block].metaparams.midi_ports_connected;
	local_params.metaparams.usb_connection = param_blocks[block].metaparams.usb_connection;
	local_params.metaparams.jack_senses = param_blocks[block].metaparams.jack_senses;
	local_params.metaparams.button_exp_connected = param_blocks[block].metaparams.button_exp_connected;
	local_params.metaparams.ext_buttons_high_events = param_blocks[block].metaparams.ext_buttons_high_events;
	local_params.metaparams.ext_buttons_low_events = param_blocks[block].metaparams.ext_buttons_low_events;
	local_params.metaparams.encoder_clicks = param_blocks[block].metaparams.encoder_clicks;
	local_params.metaparams.meta_buttons[0].set_state_no_events(
		param_blocks[block].metaparams.meta_buttons[0].is_pressed());
	local_params.metaparams.function_button(FunctionButton::KnobSet)
		.set_state_no_events(param_blocks[block].metaparams.function_button(FunctionButton::KnobSet).is_pressed());
	local_params.metaparams.clipped_outs = 0;

	// 31.5 - 31.7us
	std::memcpy((void *)local_params.params.data(), &param_blocks[block].params, sizeof(Params) * block_size_);

	// 42.5us
	// for (auto i = 0u; i < block_size_; i++)
	// 	local_params.params[i] = param_blocks[block].params[i]; // 45us/49us alt

	return local_params;
}

void AudioStream::return_cached_params(unsigned block) {
	// copy midi_poly_chans back so Controls can read it
	param_blocks[block].metaparams.midi_poly_chans = local_params.metaparams.midi_poly_chans;
	param_blocks[block].metaparams.midi_14bit_mode = local_params.metaparams.midi_14bit_mode;
	param_blocks[block].metaparams.clipped_outs = local_params.metaparams.clipped_outs;
}

void AudioStream::set_block_spans() {
	audio_blocks[0].in_codec = {audio_in_block.codec[0].data(), block_size_};
	audio_blocks[1].in_codec = {std::next(audio_in_block.codec[0].begin(), block_size_), block_size_};

	audio_blocks[0].out_codec = {audio_out_block.codec[0].data(), block_size_};
	audio_blocks[1].out_codec = {std::next(audio_out_block.codec[0].begin(), block_size_), block_size_};

	audio_blocks[0].in_ext_codec = {audio_in_block.ext_codec[0].data(), block_size_};
	audio_blocks[1].in_ext_codec = {std::next(audio_in_block.ext_codec[0].begin(), block_size_), block_size_};

	audio_blocks[0].out_ext_codec = {audio_out_block.ext_codec[0].data(), block_size_};
	audio_blocks[1].out_ext_codec = {std::next(audio_out_block.ext_codec[0].begin(), block_size_), block_size_};
}

void AudioStream::update_audio_settings() {
	auto [sample_rate, block_size, max_retries, _] = patch_loader.get_audio_settings();

	overrun_handler.set_max_retry(max_retries);

	if (sample_rate != sample_rate_ || block_size != block_size_) {
		// Debug::Pin1::high();

		codec_.stop();

		auto ok = (codec_.change_samplerate_blocksize(sample_rate, block_size) == CodecPCM3168::CODEC_NO_ERR);
		if (ok && ext_audio_connected)
			ok = (codec_ext_.change_samplerate_blocksize(sample_rate, block_size) == CodecPCM3168::CODEC_NO_ERR);

		if (ok) {

			if (sample_rate_ != sample_rate) {
				sample_rate_ = sample_rate;
				player.set_samplerate(sample_rate);
				param_blocks[0].metaparams.sample_rate = sample_rate;
				param_blocks[1].metaparams.sample_rate = sample_rate;
			}

			if (block_size_ != block_size) {
				block_size_ = block_size;

				set_block_spans();

				for (auto &s : param_state.smoothed_ins)
					s.set_size(block_size_ / GuiJackDecimation);
			}

			audio_period_ = calc_audio_period();

			codec_ext_.start();
			codec_.start();

		} else {
			pr_err("FAIL TO CHANGE SR/BS: %d/%d\n", sample_rate_, block_size_);
			codec_ext_.start();
			codec_.start();
		}
		// Debug::Pin1::low();
	}
}

uint32_t AudioStream::calc_audio_period() {
	return (GenericTimerHz / sample_rate_) * block_size_;
}

} // namespace MetaModule
