// MetaModule prox firmware (i.MX8M Nano): A53 core 0, as on MP1 (core_a7/main.cc) and MP2 (core_a35/main.cc). It
// starts everything, then plays the audio. Core 1 runs the GUI (aux_core.cc). The M7 runs patch storage (the SD
// card), and will run the controls and USB (core_m7).

#include "audio/audio.hh"
#include "aux_core.hh"
#include "calibrate/calibration_data.hh"
#include "console.hh"
#include "console_drain.hh"
#include "copro.hh"
#include "git_version.h"
#include "ld.h"
#include "patch_file/file_storage_proxy.hh"
#include "patch_play/patch_mod_queue.hh"
#include "patch_play/patch_player.hh"
#include "patch_play/patch_playloader.hh"
#include "static_buffers.hh"
#include <cstdio>

extern "C" uint32_t SystemCoreClock; // system_init.cc

int main() {
	using namespace MetaModule;

	A53Console::init();
	printf("\n\nMetaModule Pro (prox: i.MX8M Nano)\n");
	printf("Build: %s (%s)\n", GIT_HASH.data(), GIT_COMMIT_TIME.data());
	printf("Version: %s\n", GIT_FIRMWARE_VERSION_TAG.data());
	printf("A53s at %u MHz, heap %zu MB\n", unsigned(SystemCoreClock / 1'000'000), heap_region_size() / (1024 * 1024));
	// Line-buffered, so lines from the cores don't interleave
	setvbuf(stdout, nullptr, _IOLBF, 256);

	StaticBuffers::init();

	// No NOR flash (conf/qspi_flash_conf.hh), so no calibration data: the defaults
	CalData cal;
	cal.reset_to_default();

	if (!start_m7())
		printf("M7 is not running: no patch storage!\n");

	// Core 1's and the M7's console output (see console.hh)
	static ConsoleDrain console_drain{
		{&StaticBuffers::console_buffers[0], &StaticBuffers::console_buffers[1], &StaticBuffers::console_buffers[2]}};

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

	// Core 1 runs the GUI and plays part of the patch. This returns once it's ready for the audio.
	static AuxCoreObjects aux_objects{patch_player, patch_playloader, file_storage, open_patches_manager, patch_mod_queue};
	if (!start_aux_core(aux_objects, [] { console_drain.process(); }))
		printf("A53 core 1 is not running: no GUI!\n");

	StaticBuffers::sync_params.clear();
	audio.start();

	// Same as MP1's main loop (core_a7/main.cc)
	while (true) {
		console_drain.process();
		audio.handle_overruns();

		if (audio.get_audio_errors() > 0) {
			pr_err("Audio error\n");
			audio.start();
		}
	}
}
