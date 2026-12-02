#pragma once
#include "conf/patch_conf.hh"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

namespace MetaModule
{

// Tabulates and smooths live CPU load measurements from all the cores playing the patch, and makes them available to
// the GUI. Core 1 is the audio core (it calls finish_block()); the others are the aux cores (1 on MP1 and MP2, 2 on
// prox), which tally their own modules and cables.
class LiveLoadMeter {
public:
	static constexpr unsigned MaxCores = 4;
	static constexpr unsigned MaxModules = MAX_MODULES_IN_PATCH;

	// All loads are percent of the audio block period, in tenths of a percent
	// (e.g. 123 => 12.3%)
	struct Loads {
		uint16_t overhead;
		uint16_t mappings;
		uint16_t sync;
		std::array<uint16_t, MaxCores> core_modules; // each core's modules
		std::array<uint16_t, MaxCores> core_cables;	 // each core's cable processing (parallel work)
		uint16_t midi;
		uint16_t sync2; // Core 1 waiting at the second join (for the other cores' cables)
		std::array<uint16_t, MaxModules> modules;
		bool valid;
	};

	// -- Audio context (Core 1) --

	// Time to process one audio frame in AudioStream::process()
	void tally_frame(uint32_t loop_ticks) {
		frame_loop_ticks += loop_ticks;
	}

	// Time AudioStream::process() spends handling the MIDI stream (counted as
	// MIDI, not Mappings, even though it happens inside the frame loop)
	void tally_midi_stream(uint32_t midi_ticks) {
		midi_stream_ticks += midi_ticks;
	}

	// Times from PatchPlayer::update_patch(): total time, time running this core's modules,
	// time spent waiting for the other core to finish its modules (first join),
	// and time spent waiting for the other core's cables (second join)
	void tally_update_patch(uint32_t total_ticks,
							uint32_t module_ticks,
							uint32_t wait_ticks,
							uint32_t cable_ticks,
							uint32_t midi_ticks,
							uint32_t wait2_ticks) {
		update_patch_ticks += total_ticks;
		core1_module_ticks += module_ticks;
		sync_ticks += wait_ticks;
		midi_pulse_ticks += midi_ticks;
		core1_cable_ticks += cable_ticks;
		sync2_ticks += wait2_ticks;
	}

	// -- Either core, for the modules it runs --

	// Per-module measurement costs ~2-3% on medium patches, so it only runs
	// while something is displaying it (the Load Balance panel)
	bool detailed() const {
		return detailed_.load(std::memory_order_relaxed);
	}

	void set_detailed(bool on) {
		// Seed the per-module smoothing from the first fully-measured blocks,
		// so the values are usable right away instead of slowly ramping up
		if (on && !detailed())
			module_seed_blocks.store(2, std::memory_order_relaxed);

		detailed_.store(on, std::memory_order_relaxed);
	}

	// Free-running totals: each core adds time for its own modules, and
	// finish_block() (on Core 1) samples the deltas
	void tally_module(unsigned module_id, uint32_t ticks) {
		if (module_id < MaxModules)
			module_ticks_total[module_id].fetch_add(ticks, std::memory_order_relaxed);
	}

	void finish_block(uint32_t block_ticks, uint32_t period_ticks, unsigned num_modules) {
		if (period_ticks == 0)
			return;

		// Running totals used by rebalance trials to compare arrangements
		block_ticks_total.fetch_add(block_ticks, std::memory_order_relaxed);
		blocks_total.fetch_add(1, std::memory_order_relaxed);

		std::array<uint32_t, NumCategories> ticks{
			sat_sub(update_patch_ticks,
					core1_module_ticks + sync_ticks + core1_cable_ticks + midi_pulse_ticks + sync2_ticks) +
				sat_sub(block_ticks, frame_loop_ticks),						   // Overhead
			sat_sub(frame_loop_ticks, update_patch_ticks + midi_stream_ticks), // Mappings
			sync_ticks,														   // Sync
			core1_cable_ticks,												   // Cables
			core1_module_ticks,
			midi_pulse_ticks + midi_stream_ticks, // MIDI
			sync2_ticks,
		};

		// The aux cores' free-running totals: this block's share
		std::array<uint32_t, MaxCores> aux_modules{}, aux_cables{};
		for (auto core = 1u; core < MaxCores; core++) {
			auto modules_now = aux_module_ticks[core].load(std::memory_order_relaxed);
			auto cables_now = aux_cable_ticks[core].load(std::memory_order_relaxed);
			aux_modules[core] = modules_now - last_aux_modules[core];
			aux_cables[core] = cables_now - last_aux_cables[core];
			last_aux_modules[core] = modules_now;
			last_aux_cables[core] = cables_now;
		}

		frame_loop_ticks = 0;
		update_patch_ticks = 0;
		core1_module_ticks = 0;
		sync_ticks = 0;
		core1_cable_ticks = 0;
		midi_pulse_ticks = 0;
		midi_stream_ticks = 0;
		sync2_ticks = 0;

		auto smooth = [&](float &lpf_val, uint32_t t) {
			float frac = (float)t / (float)period_ticks;
			lpf_val = published.valid ? lpf_val + (frac - lpf_val) * Alpha : frac;
			return to_tenths(lpf_val);
		};

		Loads new_loads{
			.overhead = smooth(lpf[0], ticks[0]),
			.mappings = smooth(lpf[1], ticks[1]),
			.sync = smooth(lpf[2], ticks[2]),
			.core_modules = {},
			.core_cables = {},
			.midi = smooth(lpf[5], ticks[5]),
			.sync2 = smooth(lpf[6], ticks[6]),
			.modules = {},
			.valid = true,
		};
		new_loads.core_cables[0] = smooth(lpf[3], ticks[3]);
		new_loads.core_modules[0] = smooth(lpf[4], ticks[4]);
		for (auto core = 1u; core < MaxCores; core++) {
			new_loads.core_modules[core] = smooth(aux_modules_lpf[core], aux_modules[core]);
			new_loads.core_cables[core] = smooth(aux_cables_lpf[core], aux_cables[core]);
		}

		// Per-module loads
		if (detailed()) {
			auto seeding = module_seed_blocks.load(std::memory_order_relaxed);

			auto num = std::min(num_modules, MaxModules);
			for (auto i = 1u; i < num; i++) {
				auto total = module_ticks_total[i].load(std::memory_order_relaxed);
				float frac = (float)(total - last_module_totals[i]) / (float)period_ticks;
				last_module_totals[i] = total;

				module_lpf[i] = (published.valid && !seeding) ? module_lpf[i] + (frac - module_lpf[i]) * Alpha : frac;
				new_loads.modules[i] = to_tenths(module_lpf[i]);
			}

			if (seeding)
				module_seed_blocks.store(seeding - 1, std::memory_order_relaxed);
		}

		published = new_loads;
	}

	// Forget tallies accumulated since the last block, without disturbing the
	// smoothed values. Used when patch processing ran outside the audio context
	// (overrun retry), which would otherwise pollute the next block's numbers.
	void discard_block() {
		frame_loop_ticks = 0;
		update_patch_ticks = 0;
		core1_module_ticks = 0;
		sync_ticks = 0;
		core1_cable_ticks = 0;
		midi_pulse_ticks = 0;
		midi_stream_ticks = 0;
		sync2_ticks = 0;
		for (auto core = 1u; core < MaxCores; core++) {
			last_aux_modules[core] = aux_module_ticks[core].load(std::memory_order_relaxed);
			last_aux_cables[core] = aux_cable_ticks[core].load(std::memory_order_relaxed);
		}

		for (auto i = 0u; i < MaxModules; i++)
			last_module_totals[i] = module_ticks_total[i].load(std::memory_order_relaxed);
	}

	void reset() {
		discard_block();
		lpf.fill(0.f);
		aux_modules_lpf.fill(0.f);
		aux_cables_lpf.fill(0.f);
		module_lpf.fill(0.f);
		published = Loads{};
	}

	// The audio callback found the block took too long
	void tally_overrun() {
		overruns_total.fetch_add(1, std::memory_order_relaxed);
	}

	// -- The aux cores (core: 1 .. MaxCores-1), for their own modules and cables --

	void tally_aux_modules(unsigned core, uint32_t module_ticks) {
		if (core > 0 && core < MaxCores)
			aux_module_ticks[core].fetch_add(module_ticks, std::memory_order_relaxed);
	}

	void tally_aux_cables(unsigned core, uint32_t cable_ticks) {
		if (core > 0 && core < MaxCores)
			aux_cable_ticks[core].fetch_add(cable_ticks, std::memory_order_relaxed);
	}

	// MP1's and MP2's AuxPlayer (Core 2: the one aux core)
	void tally_core2_modules(uint32_t module_ticks) {
		tally_aux_modules(1, module_ticks);
	}

	void tally_core2_cables(uint32_t cable_ticks) {
		tally_aux_cables(1, cable_ticks);
	}

	// -- GUI --

	Loads get() const {
		return published;
	}

	// Running totals over all blocks: sampling these before and after a trial
	// period gives the average time per block and the overrun count, for
	// comparing arrangements
	struct BlockTotals {
		uint32_t ticks;
		uint32_t blocks;
		uint32_t overruns;
	};

	BlockTotals block_totals() const {
		return {block_ticks_total.load(std::memory_order_relaxed),
				blocks_total.load(std::memory_order_relaxed),
				overruns_total.load(std::memory_order_relaxed)};
	}

private:
	// Overhead, Mappings, Sync, Core 1's cables, Core 1's modules, MIDI, Sync2
	static constexpr unsigned NumCategories = 7;
	static constexpr float Alpha = 0.05f;

	static uint32_t sat_sub(uint32_t a, uint32_t b) {
		return a > b ? a - b : 0;
	}

	static uint16_t to_tenths(float frac) {
		return (uint16_t)std::min(frac * 1000.f, 65535.f);
	}

	uint32_t frame_loop_ticks = 0;
	uint32_t update_patch_ticks = 0;
	uint32_t core1_module_ticks = 0;
	uint32_t sync_ticks = 0;
	uint32_t core1_cable_ticks = 0;
	uint32_t midi_pulse_ticks = 0;
	uint32_t midi_stream_ticks = 0;
	uint32_t sync2_ticks = 0;

	std::atomic<bool> detailed_{false};
	std::atomic<uint32_t> module_seed_blocks{0};

	// Index: the aux core (1..MaxCores-1)
	std::array<std::atomic<uint32_t>, MaxCores> aux_module_ticks{};
	std::array<std::atomic<uint32_t>, MaxCores> aux_cable_ticks{};
	std::array<uint32_t, MaxCores> last_aux_modules{};
	std::array<uint32_t, MaxCores> last_aux_cables{};
	std::array<float, MaxCores> aux_modules_lpf{};
	std::array<float, MaxCores> aux_cables_lpf{};

	std::atomic<uint32_t> block_ticks_total{0};
	std::atomic<uint32_t> blocks_total{0};
	std::atomic<uint32_t> overruns_total{0};

	std::array<std::atomic<uint32_t>, MaxModules> module_ticks_total{};
	std::array<uint32_t, MaxModules> last_module_totals{};
	std::array<float, MaxModules> module_lpf{};

	std::array<float, NumCategories> lpf{};

	Loads published{};
};

} // namespace MetaModule
