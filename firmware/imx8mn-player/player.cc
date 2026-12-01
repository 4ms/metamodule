// Bare-metal headless patch player on the i.MX8MN's A53 cores (Phase 1 of the MetaModule Pro port).
//
// The same engine and modules as the headless simulator (simulator/src/headless), which was benchmarked
// under Linux on the same EVK.
//
// Plugins: the ones on the SD card are loaded first (plugins.cc: as the MetaModule loads them, with the
// firmware's DynLoader), so patches can use their modules. Then each of their modules is run on its own, as a
// test (test_plugin_modules()).
//
// The patches: from the SD card, if it has any (sd_patches.cc: found the way the MetaModule finds them, .yml
// patch files in the root of the card's FAT partition and in folders one level down, e.g.
// /patches/Djembe4verb.yml). With no card, or no patches on it, the ones built into the image (PLAYER_PATCHES,
// patches.S).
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
//
// Live mode: if a PCM3168 codec board answers (platform_audio.cc), the player instead plays each patch in
// real time on the codec, LIVE_SECONDS each, round and round: the SDMA interrupt (every 32 frames) runs the
// patch for the block, with codec inputs 1-6 on the patch's audio inputs and its audio outputs 1-8 on the codec
// outputs. It reports the load (the time in the interrupt, as a percentage of a block's 667 us).
#include "audio_wrapper.hh"
#include "drivers/cycle_counter.hh"
#include "drivers/interrupt.hh"
#include "drivers/smp.hh"
#include "load_internal_plugins.hh"
#include "m7.hh"
#include "patch-serial/yaml_to_patch.hh"
#include "patch_play/patch_player.hh"
#include "platform.hh"
#include "platform_audio.hh"
#include "plugin/Plugin.hpp"
#include "plugins.hh"
#include "sd_patches.hh"
#include "util/fixed_vector.hh"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <list>
#include <memory>
#include <optional>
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

// Runs the patch for num_samples samples, with silence in
RunResult run(Player &p, uint32_t num_samples = RunSamples) {
	std::array<AudioConf::AudioInFrame, BlockSize> in{};
	std::array<AudioConf::AudioOutFrame, BlockSize> out{};
	float sum = 0;

	auto start = Platform::ticks();
	for (uint32_t i = 0; i < num_samples; i += BlockSize) {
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
	auto n = std::min<uint32_t>(players.size(), Platform::NumCores);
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
using SDPatches::PatchText;

std::vector<PatchText> embedded_patch_texts() {
	std::vector<PatchText> patches;
	for (uint32_t i = 0; i < num_embedded_patches; i++) {
		auto &patch = embedded_patches[i];
		patches.push_back({patch.name, std::string{patch.start, patch.end}});
	}
	return patches;
}

// Loads patchdata into p. Returns false (and prints why) if it can't.
bool load(Player &p, PatchData &patchdata, bool quiet = false) {
	p.player = std::make_unique<PatchPlayer>();
	active_player = p.player.get();
	auto result = p.player->load_patch(patchdata);
	if (!result.success) {
		printf("  %-24s couldn't load: %s\n", p.name.c_str(), result.error_string.c_str());
		return false;
	}
	p.audio = std::make_unique<AudioWrapper>(*p.player);
	if (!quiet)
		printf("  %-24s %3zu modules\n", p.name.c_str(), patchdata.module_slugs.size());
	p.loaded = true;
	return true;
}

bool load(Player &p, PatchText &patch) {
	p.name = patch.name;

	PatchData patchdata;
	if (!yaml_raw_to_patch(patch.yaml.data(), patch.yaml.size(), patchdata)) {
		printf("  %-24s couldn't parse the patch\n", p.name.c_str());
		return false;
	}
	// Patch files can have a load balance from MP1 (two cores): measure and balance here instead
	patchdata.clear_load_balance();

	return load(p, patchdata);
}

//
// Plugin module test: each module the plugins registered, on its own in a patch (its first 6 inputs and 8
// outputs on the panel's jacks), for 1 s of audio with silence in. Shows they all load and run, and what each
// costs: the load over an empty patch's (just the panel's hub module).
//
// Returns a patch of some of them ("PluginMix", about 50% load on one core), so plugin modules also play live,
// and get split across cores.
//
std::optional<PatchData> test_plugin_modules() {
	constexpr uint32_t TestSamples = SampleRate;
	constexpr auto Hub = "4msCompany:HubMedium";

	auto module_patch = [&](Plugins::Module const &m) {
		PatchData patchdata;
		patchdata.patch_name = m.slug;
		patchdata.module_slugs = {Hub, m.slug};
		for (auto i = 0u; i < std::min(m.num_inputs, 6u); i++)
			patchdata.mapped_ins.push_back({.panel_jack_id = i, .ins = {{1, uint16_t(i)}}});
		for (auto i = 0u; i < std::min(m.num_outputs, 8u); i++)
			patchdata.mapped_outs.push_back({.panel_jack_id = i, .out = {1, uint16_t(i)}});
		return patchdata;
	};
	// Loads and runs the patch. Returns its load (%), or nothing if it didn't load.
	auto measure = [&](PatchData &patchdata) -> std::optional<double> {
		Player p;
		p.name = std::string_view{patchdata.patch_name};
		if (!load(p, patchdata, true))
			return {};
		active_player = p.player.get();
		p.player->rebalance_modules(PatchPlayer::Balance::UseStored);
		auto r = run(p, TestSamples);
		active_player = nullptr;
		return run_ms(r) / (double(TestSamples) / SampleRate * 10.0);
	};

	PatchData empty;
	empty.patch_name = "Empty";
	empty.module_slugs = {Hub};
	auto baseline = measure(empty).value_or(0);

	auto modules = Plugins::modules();
	printf("\nPlugin module test: each of the %zu modules on its own, 1 s of audio. Load over an empty patch's "
		   "(%.2f%%):\n",
		   modules.size(),
		   baseline);

	struct Result {
		Plugins::Module module;
		double load;
	};
	std::vector<Result> results;
	unsigned failed = 0;
	auto t0 = Platform::ticks();

	for (auto const &m : modules) {
		// (Printed first, so a module that crashes the player is named)
		printf("  %-44s %2u in %2u out ", m.slug.c_str(), m.num_inputs, m.num_outputs);
		auto patchdata = module_patch(m);
		if (auto load = measure(patchdata)) {
			printf(" load %6.2f%%\n", *load - baseline);
			results.push_back({m, *load - baseline});
		} else
			failed++;
	}

	std::ranges::sort(results, std::greater{}, &Result::load);
	printf("%zu modules ran, %u didn't load (%.1f s). The most expensive:\n",
		   results.size(),
		   failed,
		   double(Platform::ticks() - t0) / double(Platform::ticks_per_sec()));
	for (auto i = 0u; i < std::min<size_t>(results.size(), 10); i++)
		printf("  %-44s load %6.2f%%\n", results[i].module.slug.c_str(), results[i].load);

	// PluginMix: of the modules up to 10%, the most expensive of each plugin, then the next most expensive, up to
	// 50% in all (and 16 modules). Module k's first output goes to panel output k, and panel input k % 6 to its
	// first input.
	constexpr double MaxModuleLoad = 10, MaxTotal = 50;
	constexpr size_t MaxModules = 16;
	std::vector<Result const *> picks;
	std::vector<std::string_view> brands_picked;
	double total = 0;
	auto brand_of = [](std::string const &slug) {
		return std::string_view{slug}.substr(0, slug.find(':'));
	};
	for (bool first_of_each_brand : {true, false}) {
		for (auto const &r : results) {
			bool picked = std::ranges::find(picks, &r) != picks.end();
			bool brand_done = std::ranges::find(brands_picked, brand_of(r.module.slug)) != brands_picked.end();
			if (picked || r.load > MaxModuleLoad || total + r.load > MaxTotal || picks.size() >= MaxModules ||
				(first_of_each_brand && brand_done))
				continue;
			picks.push_back(&r);
			brands_picked.push_back(brand_of(r.module.slug));
			total += r.load;
		}
	}

	PatchData mix;
	mix.patch_name = "PluginMix";
	mix.module_slugs = {Hub};
	for (auto const *pick : picks) {
		auto const &r = *pick;
		auto id = uint16_t(mix.module_slugs.size());
		auto k = id - 1u;
		mix.module_slugs.push_back(r.module.slug);
		if (r.module.num_outputs && k < 8)
			mix.mapped_outs.push_back({.panel_jack_id = k, .out = {id, 0}});
		if (r.module.num_inputs) {
			auto jack = k % 6;
			auto it = std::ranges::find(mix.mapped_ins, jack, &MappedInputJack::panel_jack_id);
			if (it == mix.mapped_ins.end())
				mix.mapped_ins.push_back({.panel_jack_id = jack, .ins = {{id, 0}}});
			else
				it->ins.push_back({id, 0});
		}
	}
	if (mix.module_slugs.size() < 2)
		return {};
	printf("PluginMix: %zu of them, %.1f%% in all:", mix.module_slugs.size() - 1, total);
	for (auto i = 1u; i < mix.module_slugs.size(); i++)
		printf(" %s", mix.module_slugs[i].c_str());
	printf("\n");
	return mix;
}

//
// Live mode: the patch plays on the codec, in the SDMA interrupt
//
namespace Live
{
namespace Audio = Platform::Audio;

// Codec sample <-> volts: the firmware's default calibration (calibrate/calibration_data.hh), without the MetaModule
// hardware's output inversion
constexpr float VoltsPerCount = 10.3f / 8388608.f;
constexpr float CountsPerVolt = 8388608.f / 10.3f;

std::atomic<PatchPlayer *> playing{nullptr};

mdrivlib::CycleCounter *counter = nullptr;
// Written by the callback, read by main()
std::atomic<uint64_t> busy_cycles{0};
std::atomic<uint32_t> max_cycles{0};

int32_t to_sample(float volts) {
	auto c = int32_t(volts * CountsPerVolt);
	c = std::clamp<int32_t>(c, -8388608, 8388607);
	return int32_t(uint32_t(c) << 8);
}

void callback(const int32_t *in, int32_t *out) {
	auto p = playing.load(std::memory_order_acquire);
	counter->start_measurement();

	if (p) {
		for (uint32_t f = 0; f < Audio::BlockFrames; f++) {
			for (uint32_t ch = 0; ch < Audio::NumIns; ch++)
				p->set_panel_input(ch, float(in[f * Audio::NumIns + ch] >> 8) * VoltsPerCount);

			p->update_patch();

			for (uint32_t ch = 0; ch < Audio::NumOuts; ch++)
				out[f * Audio::NumOuts + ch] = to_sample(p->get_panel_output(ch));
		}
	} else {
		std::fill(out, out + Audio::BlockFrames * Audio::NumOuts, 0);
	}

	counter->end_measurement();
	auto t = counter->get_last_measurement_raw();
	busy_cycles.fetch_add(t, std::memory_order_relaxed);
	if (t > max_cycles.load(std::memory_order_relaxed))
		max_cycles.store(t, std::memory_order_relaxed);
}

void patch_all_jacks(PatchPlayer &p) {
	for (auto i = 0u; i < Audio::NumIns; i++)
		p.set_input_jack_patched_status(i, true);
	for (auto i = 0u; i < Audio::NumOuts; i++)
		p.set_output_jack_patched_status(i, true);
}

// Switches the codec to player p (the callback outputs silence while it switches)
void play(Player &p) {
	playing.store(nullptr, std::memory_order_release);
	// The callback runs on this core, so it isn't half-way through a block now: from here on, it sees nullptr

	active_player = p.player.get();
	patch_all_jacks(*p.player);
	// Re-assign the aux cores' modules
	p.player->rebalance_modules(PatchPlayer::Balance::UseStored);

	playing.store(p.player.get(), std::memory_order_release);
}

} // namespace Live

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

// Plays each patch on the codec for LIVE_SECONDS, round and round. Prints the load every second.
[[noreturn]] void run_live(uint32_t cpu_MHz) {
	namespace Audio = Platform::Audio;
	const double cycles_per_block = double(cpu_MHz) * 1e6 * Audio::BlockFrames / Audio::SampleRate;
	const auto ticks_per_sec = Platform::ticks_per_sec();

	for (unsigned round = 0;; round++) {
		for (auto &p : players) {
			if (!p.loaded)
				continue;
			Live::play(p);
			printf("\nPlaying %s on %u core%s\n", p.name.c_str(), NumCores, NumCores > 1 ? "s" : "");
			if constexpr (NumCores > 1)
				print_balance(p);

			auto st0 = Audio::stats();
			Live::busy_cycles.store(0);
			Live::max_cycles.store(0);
			auto next = Platform::ticks() + ticks_per_sec;
			for (unsigned sec = 1; sec <= LIVE_SECONDS; sec++) {
				// Experiment: the second half of the time with silence on the patch's inputs
				while (Platform::ticks() < next)
					asm volatile("wfi");
				next += ticks_per_sec;

				auto st = Audio::stats();
				auto blocks = st.blocks - st0.blocks;
				auto busy = Live::busy_cycles.exchange(0);
				auto max = Live::max_cycles.exchange(0);
				printf("  %2us: load %5.1f%% avg, %5.1f%% max. %u blocks, late %u, SAI errors %u\n",
					   sec,
					   blocks ? 100.0 * double(busy) / (double(blocks) * cycles_per_block) : 0.0,
					   100.0 * double(max) / cycles_per_block,
					   unsigned(blocks),
					   unsigned(st.late - st0.late),
					   unsigned(st.sai_errors - st0.sai_errors));
				st0 = st;
			}
		}
		if (round == 0)
			printf("\nDone. (Keeps playing the patches in turn)\n");
	}
}

} // namespace

int main() {
	setvbuf(stdout, nullptr, _IONBF, 0);

	auto mhz = Platform::set_cpu_clock(CpuMHz, VddArm_mV);
	// DDR self-refresh off: with it on, live play measured up to 5 points of load more, and the benchmark up to 2
	// (see platform.hh)
	Platform::set_ddr_self_refresh(false);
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

	if (M7::start())
		M7::test_messages(10000);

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

	// Audio: if a codec answers, play the patches live (it outputs silence until a patch plays)
	static mdrivlib::CycleCounter live_counter;
	Live::counter = &live_counter;
	bool live = Platform::Audio::init(Live::callback) >= 0;
	if (live)
		printf("PCM3168 codec found: after the benchmark, playing the patches live, %u s each\n",
			   unsigned(LIVE_SECONDS));

	std::list<rack::plugin::Plugin> builtin_plugins;
	load_internal_plugins(builtin_plugins);
	unsigned num_modules = 0;
	for (auto brand : ModuleFactory::getAllBrands())
		num_modules += ModuleFactory::getAllModuleSlugs(brand).size();
	printf("%u modules registered\n", num_modules);

	MetaModule::start_module_threads();

	std::optional<PatchData> plugin_mix;
	if (Plugins::load_from_sd_card())
		plugin_mix = test_plugin_modules();

	auto patches = SDPatches::read();
	if (patches.empty()) {
		printf("Playing the patches built into the image\n");
		patches = embedded_patch_texts();
	}

	printf("Loading %zu patches:\n", patches.size() + (plugin_mix ? 1 : 0));
	players.resize(patches.size() + (plugin_mix ? 1 : 0));
	for (uint32_t i = 0; i < patches.size(); i++)
		load(players[i], patches[i]);
	if (plugin_mix) {
		players.back().name = "PluginMix";
		load(players.back(), *plugin_mix);
	}
	patches.clear();

	// The benchmark (also with the codec board: so live and benchmark numbers are from the same patches and build)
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

	if (live) {
		Platform::Audio::start();
		run_live(mhz); // doesn't return
	}

	if constexpr (NumCores == 1)
		run_four_at_once();

	printf("\nDone.\n");
	while (true)
		asm volatile("wfi");
}
