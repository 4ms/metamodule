// Bare-metal headless patch player on the i.MX8MN's A53 cores (Phase 1 of the MetaModule Pro port).
//
// The same engine and modules as the headless simulator (simulator/src/headless), which was benchmarked
// under Linux on the same EVK. The patches are built into the image (patches.S).
//
// The engine is built for NumCores cores (PLAYER_CORES: one image per core count, see CMakeLists.txt).
// With more than one, each patch is split across the cores the way the MetaModule firmware does it:
// the engine's load balancer measures each module and assigns it to a core, and every sample, core 0
// signals the aux cores (an SGI) to play their modules, plays its own, then they exchange cable values.
// The aux cores here do what MP1/MP2's AuxPlayer (core_a7/aux_core_player.hh) does, minus the GUI.
//
// With one core it also runs patches 0-3 on cores 0-3 at once, like four headless simulators under Linux.
//
// Each run processes RunSamples samples of silence in blocks of 32 (as main-headless.cc does) and
// reports the time and the load: the time as a percentage of the audio's duration at 48 kHz.
#include "audio_wrapper.hh"
#include "drivers/cycle_counter.hh"
#include "drivers/interrupt.hh"
#include "drivers/smp.hh"
#include "load_internal_plugins.hh"
#include "patch-serial/yaml_to_patch.hh"
#include "patch_play/patch_player.hh"
#include "platform.hh"
#include "plugin/Plugin.hpp"
#include "util/fixed_vector.hh"
#include <array>
#include <atomic>
#include <cstdio>
#include <list>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace MetaModule
{
void start_module_threads();
}

// patches.S
struct EmbeddedPatch {
	const char *name;
	const char *start;
	const char *end;
};
extern "C" const EmbeddedPatch embedded_patches[];
extern "C" const uint32_t num_embedded_patches;

namespace
{
using namespace MetaModule;
using namespace MetaModule::Headless;
using mdrivlib::SMPControl;
using mdrivlib::SMPThread;

constexpr uint32_t CpuMHz = 1500;
constexpr uint32_t VddArm_mV = 1000;

constexpr uint32_t SampleRate = 48000;
constexpr uint32_t BlockSize = 32;
constexpr uint32_t RunSamples = RUN_SECONDS * SampleRate;

constexpr unsigned NumCores = MulticorePlayer::NumCores;

struct Player {
	std::string name;
	std::unique_ptr<PatchPlayer> player;
	std::unique_ptr<AudioWrapper> audio;
	bool loaded = false;
};

std::vector<Player> players;

struct RunResult {
	uint64_t ticks = 0;
	float checksum = 0;
};

// Runs the patch for RunSamples samples, with silence in
RunResult run(Player &p) {
	std::array<AudioConf::AudioInFrame, BlockSize> in{};
	std::array<AudioConf::AudioOutFrame, BlockSize> out{};
	float sum = 0;

	auto start = Platform::ticks();
	for (uint32_t i = 0; i < RunSamples; i += BlockSize) {
		p.audio->process(in, out);
		sum += out[0].chan[0] + out[0].chan[1];
	}
	return {Platform::ticks() - start, sum};
}

double run_ms(RunResult const &r) {
	return double(r.ticks) * 1000.0 / double(Platform::ticks_per_sec());
}

double run_load(RunResult const &r) {
	return run_ms(r) / (double(RunSamples) / SampleRate * 10.0);
}

void print_result(const char *label, const Player &p, const RunResult &r) {
	printf("  %-8s %-24s %8.1f ms   load %6.2f%%   (checksum %g)\n",
		   label,
		   p.name.c_str(),
		   run_ms(r),
		   run_load(r),
		   r.checksum);
}

//
// Aux cores (with NumCores > 1): they play their share of the active patch's modules when core 0 signals
// them, as MP1/MP2's AuxPlayer does
//
PatchPlayer *active_player = nullptr;
std::array<FixedVector<unsigned, MAX_MODULES_IN_PATCH>, NumCores> aux_modules;
std::atomic<unsigned> aux_cores_ready{0};

template<unsigned Core>
void play_on(PatchPlayer &p) {
	if constexpr (Core < NumCores) {
		for (auto module_i : aux_modules[Core])
			p.step_module(module_i);
		p.process_outputs_samecore<Core>();
	}
}

template<unsigned Core>
void cables_on(PatchPlayer &p) {
	if constexpr (Core < NumCores) {
		p.process_outputs_diffcore<Core>();
		p.process_summed_inputs<Core>();
	}
}

void on_new_module_list() {
	auto core = Platform::core_id();
	if constexpr (NumCores == 2) {
		// MP1/MP2's layout (multicore_play.hh): the count, then the ids from register 2
		auto &ids = aux_modules[1];
		ids.clear();
		auto num = SMPControl::read(SMPRegister::NumModulesInPatch);
		for (auto i = 0u; i < num && i < ids.max_size(); i++)
			ids.push_back(SMPControl::read(i + 2));
	} else if (core < NumCores) {
		MulticorePlayer::read_module_list(core, aux_modules[core]);
	}
	SMPThread::signal_done();
}

void on_play_modules() {
	if (active_player) {
		switch (Platform::core_id()) {
			case 1:
				play_on<1>(*active_player);
				break;
			case 2:
				play_on<2>(*active_player);
				break;
			case 3:
				play_on<3>(*active_player);
				break;
		}
	}
	SMPThread::signal_done();
}

void on_process_cables() {
	if (active_player) {
		switch (Platform::core_id()) {
			case 1:
				cables_on<1>(*active_player);
				break;
			case 2:
				cables_on<2>(*active_player);
				break;
			case 3:
				cables_on<3>(*active_player);
				break;
		}
	}
	SMPThread::signal_done();
}

constexpr auto NewModuleListIRQn = SMPControl::IRQn(SMPCommand::NewModuleList);
constexpr auto PlayModuleListIRQn = SMPControl::IRQn(SMPCommand::PlayModuleList);
constexpr auto ProcessCablesIRQn = SMPControl::IRQn(SMPCommand::ProcessCables);

// Core 0: the handlers (the table is shared by all cores)
void register_aux_handlers() {
	mdrivlib::InterruptManager::register_isr(NewModuleListIRQn, on_new_module_list);
	mdrivlib::InterruptManager::register_isr(PlayModuleListIRQn, on_play_modules);
	mdrivlib::InterruptManager::register_isr(ProcessCablesIRQn, on_process_cables);
}

// Each aux core: enable the SGIs in its own redistributor (same priorities as MP1's AuxPlayer), then wait.
// Or, with MDRIVLIB_SMP_POLL, poll for commands and run their handlers (lowest channel first).
void aux_core_main(uint64_t core) {
	mdrivlib::CycleCounter counter; // enables this core's PMU cycle counter (the engine's timing)

#ifdef MDRIVLIB_SMP_POLL
	aux_cores_ready.fetch_add(1, std::memory_order_release);
	while (true) {
		auto bits = SMPControl::take_pending(core);
		while (bits) {
			auto channel = __builtin_ctz(bits);
			bits &= bits - 1;
			mdrivlib::InterruptManager::callISR(SMPControl::IRQn(channel));
		}
	}
#endif

	using mdrivlib::InterruptControl;
	InterruptControl::set_irq_priority(NewModuleListIRQn, 0, 0);
	InterruptControl::enable_irq(NewModuleListIRQn);
	InterruptControl::set_irq_priority(PlayModuleListIRQn, 1, 0);
	InterruptControl::enable_irq(PlayModuleListIRQn);
	InterruptControl::set_irq_priority(ProcessCablesIRQn, 1, 0);
	InterruptControl::enable_irq(ProcessCablesIRQn);

	aux_cores_ready.fetch_add(1, std::memory_order_release);

	while (true)
		asm volatile("wfi");
}

//
// Four patches at once (with NumCores == 1): core n runs patch n
//
std::atomic<bool> go{false};
std::array<std::atomic<bool>, Platform::NumCores> ready{};
std::array<std::atomic<bool>, Platform::NumCores> done{};
std::array<RunResult, Platform::NumCores> results{};

void run_on_this_core(uint64_t index) {
	ready[Platform::core_id()] = true;
	while (!go.load(std::memory_order_acquire))
		;
	results[index] = run(players[index]);
	done[index].store(true, std::memory_order_release);
}

void run_four_at_once() {
	auto n = std::min<uint32_t>(num_embedded_patches, Platform::NumCores);
	printf("\nPatches 0-%u on cores 0-%u at the same time (one core each):\n", unsigned(n - 1), unsigned(n - 1));
	for (uint32_t core = 1; core < n; core++) {
		auto err = Platform::start_core(core, run_on_this_core, core);
		if (err)
			printf("Core %u didn't start: PSCI error %lld\n", unsigned(core), (long long)err);
	}
	auto t0 = Platform::ticks();
	for (uint32_t core = 1; core < n; core++) {
		while (!ready[core] && Platform::ticks() - t0 < Platform::ticks_per_sec())
			;
	}

	go.store(true, std::memory_order_release);
	results[0] = run(players[0]);
	done[0] = true;

	for (uint32_t i = 0; i < n; i++) {
		while (!done[i].load(std::memory_order_acquire))
			;
		char label[16];
		snprintf(label, sizeof label, "core %u", unsigned(i));
		print_result(label, players[i], results[i]);
	}
}

//
// Loading
//
bool load(Player &p, const EmbeddedPatch &patch) {
	p.name = patch.name;
	std::string yaml{patch.start, patch.end};

	PatchData patchdata;
	if (!yaml_raw_to_patch(yaml.data(), yaml.size(), patchdata)) {
		printf("%s: couldn't parse the patch\n", patch.name);
		return false;
	}
	// Patch files can have a load balance from MP1 (two cores): measure and balance here instead
	patchdata.clear_load_balance();

	p.player = std::make_unique<PatchPlayer>();
	active_player = p.player.get();
	auto result = p.player->load_patch(patchdata);
	if (!result.success) {
		printf("%s: couldn't load: %s\n", patch.name, result.error_string.c_str());
		return false;
	}
	p.audio = std::make_unique<AudioWrapper>(*p.player);
	printf("  %-24s %3zu modules\n", patch.name, patchdata.module_slugs.size());
	p.loaded = true;
	return true;
}

// How the balancer split the patch: modules per core, and each core's share of the measured module time
void print_balance(Player const &p) {
	auto &cores = p.player->get_module_cores();
	auto &loads = p.player->get_module_loads();
	std::array<unsigned, NumCores> count{};
	std::array<uint64_t, NumCores> sum{};
	uint64_t total = 0;
	for (auto i = 1u; i < cores.size() && i < loads.size(); i++) {
		if (cores[i] < NumCores) {
			count[cores[i]]++;
			sum[cores[i]] += loads[i];
			total += loads[i];
		}
	}
	printf("           split:");
	for (auto c = 0u; c < NumCores; c++)
		printf("  core %u: %2u modules %3.0f%%", c, count[c], total ? 100.0 * sum[c] / total : 0.0);
	printf("\n");
}

} // namespace

int main() {
	setvbuf(stdout, nullptr, _IONBF, 0);

	auto mhz = Platform::set_cpu_clock(CpuMHz, VddArm_mV);
	printf("A53 clock: %u MHz. Patch player built for %u core%s%s\n",
		   unsigned(mhz),
		   NumCores,
		   NumCores > 1 ? "s" : "",
#ifdef MDRIVLIB_SMP_POLL
		   NumCores > 1 ? " (aux cores poll for commands)" : ""
#else
		   NumCores > 1 ? " (aux cores take SGIs)" : ""
#endif
	);

	mdrivlib::CycleCounter counter; // enables core 0's PMU cycle counter

	if constexpr (NumCores > 1) {
		// The aux cores must be running before a patch is loaded: loading assigns their modules
		register_aux_handlers();
		SMPThread::init();
		for (auto core = 1u; core < NumCores; core++) {
			auto err = Platform::start_core(core, aux_core_main, core);
			if (err)
				printf("Core %u didn't start: PSCI error %lld\n", core, (long long)err);
		}
		auto t0 = Platform::ticks();
		while (aux_cores_ready.load(std::memory_order_acquire) < NumCores - 1) {
			if (Platform::ticks() - t0 > Platform::ticks_per_sec()) {
				printf("Only %u aux cores started\n", aux_cores_ready.load());
				break;
			}
		}
	}

	std::list<rack::plugin::Plugin> builtin_plugins;
	load_internal_plugins(builtin_plugins);
	unsigned num_modules = 0;
	for (auto brand : ModuleFactory::getAllBrands())
		num_modules += ModuleFactory::getAllModuleSlugs(brand).size();
	printf("%u modules registered\n", num_modules);

	MetaModule::start_module_threads();

	printf("Loading %u patches:\n", unsigned(num_embedded_patches));
	players.resize(num_embedded_patches);
	for (uint32_t i = 0; i < num_embedded_patches; i++)
		load(players[i], embedded_patches[i]);

	printf("\nEach patch on %u core%s, %u s of audio:\n", NumCores, NumCores > 1 ? "s" : "", unsigned(RUN_SECONDS));
	for (auto &p : players) {
		if (!p.loaded)
			continue;
		// Re-assign the aux cores' modules (loading the next patch replaced them)
		active_player = p.player.get();
		p.player->rebalance_modules(PatchPlayer::Balance::UseStored);
		char label[16];
		snprintf(label, sizeof label, "%u core%s", NumCores, NumCores > 1 ? "s" : "");
		print_result(label, p, run(p));
		if constexpr (NumCores > 1)
			print_balance(p);
	}

	if constexpr (NumCores == 1)
		run_four_at_once();

	printf("\nDone.\n");
	while (true)
		asm volatile("wfi");
}
