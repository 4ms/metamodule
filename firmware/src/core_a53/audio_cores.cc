// The audio cores (see audio_cores.hh): MP1's AuxPlayer (core_a7/aux_core_player.hh) without the GUI part (that's
// core 1's: gui_elements_reader.hh), for more than one aux core (as imx8mn-player/player.cc does), polling for
// the commands instead of taking SGIs.
#include "audio_cores.hh"
#include "core_a7/smp_api.hh"
#include "drivers/secondary_core_control.hh"
#include "drivers/smp.hh"
#include "patch_play/multicore_play.hh"
#include "patch_play/patch_player.hh"
#include "util/fixed_vector.hh"
#include <atomic>
#include <cstdio>

extern "C" void aux_core_startup(); // mdrivlib boot/aux_core_startup.s
extern "C" uint32_t HAL_GetTick();

namespace MetaModule
{

namespace
{
using mdrivlib::SMPControl;
using mdrivlib::SMPThread;
constexpr auto NumCores = SMPControl::NumCores;

PatchPlayer *player = nullptr;
std::atomic<unsigned> cores_ready = 0;

// Each aux core's module list (index: aux core 1..NumCores-1)
std::array<FixedVector<unsigned, MAX_MODULES_IN_PATCH>, NumCores> module_ids;

// Aux is the engine's aux core number (1..NumCores-1), which the cable templates take
template<unsigned Aux>
void play_modules() {
	auto &p = *player;
	mdrivlib::CycleCounter time;

	// The load measurement's "core 2" numbers are aux core 1's (MP1 has one aux core)
	uint32_t module_ticks = 0;
	if (p.live_load.detailed()) {
		// Chained per-module timing, as AuxPlayer's
		time.start_measurement();
		for (auto module_i : module_ids[Aux]) {
			p.step_module(module_i);
			time.start_measurement();
			auto ticks = time.get_last_period_raw();
			p.live_load.tally_module(module_i, ticks);
			module_ticks += ticks;
		}
	} else {
		time.start_simple_measurement();
		for (auto module_i : module_ids[Aux])
			p.step_module(module_i);
		module_ticks = time.stop_simple_measurement();
	}

	time.start_simple_measurement();
	p.process_outputs_samecore<Aux>();
	auto cable_ticks = time.stop_simple_measurement();

	if constexpr (Aux == 1) {
		p.live_load.tally_core2_modules(module_ticks);
		p.live_load.tally_core2_cables(cable_ticks);
	}
}

template<unsigned Aux>
void process_cables() {
	auto &p = *player;
	mdrivlib::CycleCounter time;
	time.start_simple_measurement();
	p.process_outputs_diffcore<Aux>();
	p.process_summed_inputs<Aux>();
	if constexpr (Aux == 1)
		p.live_load.tally_core2_cables(time.stop_simple_measurement());
}

template<unsigned Aux>
[[noreturn]] void poll_loop(unsigned core) {
	cores_ready.fetch_add(1, std::memory_order_release);

	while (true) {
		auto bits = SMPControl::take_pending(core);
		if (!bits)
			continue;

		if (bits & (1u << SMPCommand::NewModuleList)) {
			MulticorePlayer::read_module_list(Aux, module_ids[Aux]);
			SMPThread::signal_done();
		}
		if (bits & (1u << SMPCommand::PlayModuleList)) {
			if constexpr (Aux < NumCores)
				play_modules<Aux>();
			SMPThread::signal_done();
		}
		if (bits & (1u << SMPCommand::ProcessCables)) {
			if constexpr (Aux < NumCores)
				process_cables<Aux>();
			SMPThread::signal_done();
		}
	}
}
} // namespace

bool start_audio_cores(PatchPlayer &patch_player) {
	static_assert(NumCores == 3, "prox plays audio on cores 0, 2 and 3: see cmake/imx8m.cmake");
	player = &patch_player;

	for (unsigned n = 1; n < NumCores; n++) {
		auto core = SMPControl::aux_core(n);
		if (auto err = mdrivlib::SecondaryCore::start(core, aux_core_startup, core); err != 0) {
			printf("A53 core %u: failed to start (%d)\n", core, int(err));
			return false;
		}
	}

	for (auto start = HAL_GetTick(); cores_ready.load(std::memory_order_acquire) < NumCores - 1;) {
		if (HAL_GetTick() - start > 100) {
			printf("A53 audio cores: only %u of %u started\n", cores_ready.load(), unsigned(NumCores - 1));
			return false;
		}
	}
	return true;
}

void run_audio_core() {
	auto core = mdrivlib::get_core_id();
	switch (SMPControl::aux_index(core)) {
		case 1:
			poll_loop<1>(core);
		case 2:
			poll_loop<2>(core);
		default:
			while (true)
				asm volatile("wfi");
	}
}

} // namespace MetaModule
