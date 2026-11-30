// Bare-metal headless patch player on the i.MX8MN's four A53 cores (Phase 1 of the MetaModule Pro port).
//
// The same engine and modules as the headless simulator (simulator/src/headless), which was benchmarked
// under Linux on the same EVK. The patches are built into the image (patches.S).
//
// 1. Each patch runs alone on core 0.
// 2. Then core n runs patch n (n = 0..3), all four at once, like four headless simulators under Linux.
//
// Each run processes RunSamples samples of silence in blocks of 32 (as main-headless.cc does) and
// reports the time and the load: the time as a percentage of the audio's duration at 48 kHz.
#include "audio_wrapper.hh"
#include "load_internal_plugins.hh"
#include "patch-serial/yaml_to_patch.hh"
#include "patch_play/patch_player.hh"
#include "platform.hh"
#include "plugin/Plugin.hpp"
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

constexpr uint32_t CpuMHz = 1500;
constexpr uint32_t VddArm_mV = 1000;

constexpr uint32_t SampleRate = 48000;
constexpr uint32_t BlockSize = 32;
constexpr uint32_t RunSamples = RUN_SECONDS * SampleRate;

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

void print_result(const char *label, const Player &p, const RunResult &r) {
	auto ms = double(r.ticks) * 1000.0 / double(Platform::ticks_per_sec());
	auto load = ms / (double(RunSamples) / SampleRate * 10.0);
	printf("  %-8s %-28s %8.1f ms   load %6.2f%%   (checksum %g)\n", label, p.name.c_str(), ms, load, r.checksum);
}

// The four-core run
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

bool load(Player &p, const EmbeddedPatch &patch) {
	p.name = patch.name;
	std::string yaml{patch.start, patch.end};

	PatchData patchdata;
	if (!yaml_raw_to_patch(yaml.data(), yaml.size(), patchdata)) {
		printf("%s: couldn't parse the patch\n", patch.name);
		return false;
	}

	p.player = std::make_unique<PatchPlayer>();
	auto result = p.player->load_patch(patchdata);
	if (!result.success) {
		printf("%s: couldn't load: %s\n", patch.name, result.error_string.c_str());
		return false;
	}
	p.audio = std::make_unique<AudioWrapper>(*p.player);
	printf("  %-28s %3zu modules\n", patch.name, patchdata.module_slugs.size());
	p.loaded = true;
	return true;
}

} // namespace

int main() {
	setvbuf(stdout, nullptr, _IONBF, 0);

	auto mhz = Platform::set_cpu_clock(CpuMHz, VddArm_mV);
	printf("A53 clock: %u MHz\n", unsigned(mhz));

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

	printf("\nEach patch alone on core 0, %u s of audio:\n", unsigned(RUN_SECONDS));
	for (auto &p : players) {
		if (p.loaded)
			print_result("core 0", p, run(p));
	}

	auto n = std::min<uint32_t>(num_embedded_patches, Platform::NumCores);
	printf("\nPatches 0-%u on cores 0-%u at the same time:\n", unsigned(n - 1), unsigned(n - 1));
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

	printf("\nDone.\n");
	while (true)
		asm volatile("wfi");
}
