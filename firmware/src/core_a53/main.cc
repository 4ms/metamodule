// MetaModule prox firmware (i.MX8M Nano): A53 core 0, as on MP1 (core_a7/main.cc) and MP2 (core_a35/main.cc). It
// starts everything, then plays the audio. Core 1 runs the GUI (aux_core.cc). The M7 runs patch storage (the SD
// card), and will run the controls and USB (core_m7).

#include "audio/audio.hh"
#include "audio_cores.hh"
#include "aux_core.hh"
#include "board_pads.hh"
#include "calibrate/calibration_data.hh"
#include "console.hh"
#include "console/uart_log.hh"
#include "console_drain.hh"
#include "coreproc_plugin/async_thread_control.hh"
#include "copro.hh"
#include "git_version.h"
#include "ld.h"
#include "patch_file/file_storage_proxy.hh"
#include "patch_play/patch_mod_queue.hh"
#include "patch_play/patch_player.hh"
#include "patch_play/patch_playloader.hh"
#include "static_buffers.hh"
#include <algorithm>
#include <cstdio>

extern "C" uint32_t SystemCoreClock; // system_init.cc

int main() {
	using namespace MetaModule;

	A53Console::init();

	// p1: every pad to p1 in a known state, first (see board_pads.hh)
	init_board_pads();

#ifdef PROX_EVK
	printf("\n\nMetaModule Pro (prox: i.MX8M Nano, on the 8MNANOLPD4-EVK)\n");
#else
	printf("\n\nMetaModule Pro (prox: i.MX8M Nano, on p1)\n");
#endif
	printf("Build: %s (%s)\n", GIT_HASH.data(), GIT_COMMIT_TIME.data());
	printf("Version: %s\n", GIT_FIRMWARE_VERSION_TAG.data());
	printf("A53s at %u MHz, heap %zu MB\n", unsigned(SystemCoreClock / 1'000'000), heap_region_size() / (1024 * 1024));
	// Line-buffered, so lines from the cores don't interleave
	setvbuf(stdout, nullptr, _IOLBF, 256);

	StaticBuffers::init();

	// Just use defaults until we implement calibration routine (which entails giving NOR access to A53)
	CalData cal;
	cal.reset_to_default();

	if (!start_m7())
		printf("M7 is not running: no patch storage!\n");

	// Core 1's and the M7's console output (see console.hh)
	static ConsoleDrain console_drain{
		{&StaticBuffers::console_buffers[0], &StaticBuffers::console_buffers[1], &StaticBuffers::console_buffers[2]}};
	// Our own output goes to the UART directly, except while the USB console is sending the buffers (console.cc)
	UartLog::use_buffer(&StaticBuffers::console_buffers[0]);

	// Patch storage, on the M7
	static FileStorageComm storage_comm{StaticBuffers::storage_message};
	static PatchDirList patch_dir_list;
	static FileStorageProxy file_storage{
		StaticBuffers::raw_patch_data, storage_comm, patch_dir_list, StaticBuffers::storage_list_buffer};

	static PatchPlayer patch_player;
	static OpenPatchManager open_patches_manager;
	static PatchPlayLoader patch_playloader{file_storage, open_patches_manager, patch_player};
	static PatchModQueue patch_mod_queue;

	// Initializes the codec. The audio starts once the GUI is up.
	static AudioStream audio{patch_player,
							 StaticBuffers::audio_in_dma_block,
							 StaticBuffers::audio_out_dma_block,
							 StaticBuffers::sync_params,
							 patch_playloader,
							 StaticBuffers::param_blocks,
							 patch_mod_queue};
	audio.set_calibration(cal);

	// The modules' async tasks: this core's share (and the handler for core 1's), before core 1 starts
	start_module_threads();

	// Cores 2 and 3 play their parts of the patch (core 0 plays the rest). Before core 1 starts the GUI, which loads
	// patches.
	if (!start_audio_cores(patch_player))
		printf("A53 audio cores 2 and 3 are not running: patches won't play!\n");

	// Core 1 runs the GUI. This returns once it's ready for the audio.
	static AuxCoreObjects aux_objects{
		patch_player, patch_playloader, file_storage, open_patches_manager, patch_mod_queue};
	if (!start_aux_core(aux_objects, [] { console_drain.process(); }))
		printf("A53 core 1 is not running: no GUI!\n");

	StaticBuffers::sync_params.clear();
	audio.start();

	// While a patch plays: its name and the audio load (the smoothed load the GUI shows, MetaParams::audio_load),
	// every few seconds
	constexpr uint32_t LoadReportMs = 3000;
	uint32_t last_report_tm = HAL_GetTick();
	unsigned peak_load = 0;

	// Same as MP1's main loop (core_a7/main.cc)
	while (true) {
		console_drain.process();

		// if (patch_playloader.is_playing()) {
		// 	peak_load = std::max<unsigned>(peak_load, StaticBuffers::param_blocks[0].metaparams.audio_load);
		// 	peak_load = std::max<unsigned>(peak_load, StaticBuffers::param_blocks[1].metaparams.audio_load);

		// 	if (HAL_GetTick() - last_report_tm >= LoadReportMs) {
		// 		last_report_tm = HAL_GetTick();
		// 		auto load = StaticBuffers::param_blocks[0].metaparams.audio_load;
		// 		// (Core 1 can change the patch meanwhile: the name might be stale)
		// 		auto *patch = open_patches_manager.get_playing_patch();
		// 		printf("Playing \"%s\": load %u%% (peak %u%%)\n",
		// 			   patch ? patch->patch_name.c_str() : "?",
		// 			   unsigned(load),
		// 			   peak_load);
		// 		peak_load = 0;
		// 	}
		// } else {
		// 	last_report_tm = HAL_GetTick();
		// 	peak_load = 0;
		// }

		audio.handle_overruns();

		if (audio.get_audio_errors() > 0) {
			pr_err("Audio error\n");
			audio.start();
		}
	}
}
