// A53 core 1 (MP1's A7 core 2), as on MP1 (core_a7/aux_core_main.cc) and MP2 (core_a35/aux_core.cc): it runs
// the GUI, and once a block, when the audio stream on core 0 signals it with an SGI, reads the text displays the
// GUI watches (gui_elements_reader.hh).
//
// Unlike MP1 and MP2, it doesn't play modules: cores 0, 2 and 3 do (audio_cores.hh). The audio cores synchronize
// every sample, so the slowest sets the pace: a core that takes an interrupt for its share (and runs the GUI in
// between) slows them all. Cores 2 and 3 do nothing else, and poll.

#include "aux_core.hh"
#include "console.hh"
#include "console/uart_log.hh"
#include "coreproc_plugin/async_thread_control.hh"
#include "audio_cores.hh"
#include "core_a7/dev_drive_service.hh"
#include "core_a7/device_settings_proxy.hh"
#include "drivers/secondary_core_control.hh"
#include "drivers/system_reg.hh"
#include "gui_elements_reader.hh"
#include "dynload/plugin_manager.hh"
#include "fs/asset_drive/asset_fs.hh"
#include "fs/fatfs/ramdisk_ops.hh"
#include "fs/syscall/filesystem.hh"
#include "internal_interface/plugin_app_if_internal.hh"
#include "internal_interface/plugin_app_interface.hh"
#include "internal_plugin_manager.hh"
#include "conf/screen_conf.hh"
#include "core_intercom/shared_index.hh"
#include "drivers/display_mix.hh"
#include "drivers/lcdif.hh"
#include "drivers/mipi_dsim.hh"
#ifndef PROX_EVK
#include "drivers/panel_ili9881c_init.hh"
#include "drivers/pin.hh"
#endif
#if defined(PROX_GPU)
#include "gpu/gpu.hh"
#endif
#ifdef PROX_GPU_TEST
#include "gpu/gpu_test.hh"
#endif
#include "lvgl_display.hh"
#include "static_buffers.hh"
#include "ui.hh"
#include "usb/usb_status_reader.hh"
#include <atomic>
#include <cstdio>

extern "C" void aux_core_startup(); // mdrivlib boot/aux_core_startup.s

namespace MetaModule
{

namespace
{
// Core 1 starts at aux_main(), which gets core 0's objects from here
AuxCoreObjects const *aux_objects;

enum class AuxState { NotStarted, Started, Ready };
std::atomic<AuxState> aux_state = AuxState::NotStarted;

// CPUECTLR_EL1.SMPEN (the core takes part in the cluster's cache coherency) is set by BL31 for each core it starts.
// (MP2's A35 checks it, at EL3. At EL1 the register may not be accessible.)
constexpr bool smp_enabled() {
	return true;
}

// The display: the LCDIF scans the framebuffer out to the MIPI DSI host (conf/screen_conf.hh). On the EVK, an HDMI
// monitor through the DSI to HDMI adapter, whose bridge the M7 sets up. On p1, the ER-TFT050-10 panel (ILI9881C): the
// DSI link comes up with the video held back, the panel comes out of reset and takes its init sequence (in LP), then
// the video starts and the backlight comes on.
void start_display() {
	StaticBuffers::framebuffer.fill(0xFF000000);
	mdrivlib::SystemCache::clean_dcache_by_range(StaticBuffers::framebuffer.data(),
												 StaticBuffers::framebuffer.size() * sizeof(uint32_t));

	const auto &timing = ScreenTiming;
	printf("Display: %ux%u, %u.%03u MHz, %u DSI lanes\n",
		   unsigned(timing.hactive),
		   unsigned(timing.vactive),
		   unsigned(timing.pixel_clock_hz / 1'000'000),
		   unsigned(timing.pixel_clock_hz / 1'000 % 1'000),
		   DsiLanes);

	if (!mdrivlib::DisplayMix::init(timing.pixel_clock_hz)) {
		printf("Display: power and clocks FAILED\n");
		return;
	}

	mdrivlib::Lcdif::init(reinterpret_cast<uintptr_t>(StaticBuffers::framebuffer.data()), timing);

#ifdef PROX_EVK
	if (!mdrivlib::MipiDsim::init(timing, DsiLanes)) {
		printf("Display: MIPI DSI FAILED\n");
		return;
	}
	// The M7 restarts the HDMI bridge's timing generator now that the DSI stream runs (core_m7/main.cc)
	shared_index().display_started = 1;
#else
	if (!mdrivlib::MipiDsim::init(timing, DsiLanes, false)) {
		printf("Display: MIPI DSI FAILED\n");
		return;
	}

	// The panel: out of reset (held since boot: board_pads.hh), then its init sequence, ending with display on
	mdrivlib::Pin screen_reset{ScreenResetPin, mdrivlib::PinMode::Output};
	screen_reset.high();
	HAL_Delay(ScreenResetSettleMs);

	auto failed = mdrivlib::MipiDsim::send_init_seq(mdrivlib::Panels::ILI9881C::init_seq,
													mdrivlib::Panels::ILI9881C::DELAY);
	auto errors = mdrivlib::MipiDsim::read_and_clear_errors();
	printf("Display: panel init: %u of its writes failed, DSI errors %08x\n", failed, unsigned(errors));

	mdrivlib::MipiDsim::start_video();
	shared_index().display_started = 1;

	// The backlight, once the panel shows the (black) framebuffer
	HAL_Delay(50);
	mdrivlib::Pin backlight{ScreenBacklightPin, mdrivlib::PinMode::Output};
	backlight.high();
#endif

	auto s = mdrivlib::MipiDsim::status();
	printf("Display: running. DSI %u kHz/lane (PMS %05x), STATUS %08x, LCDIF %s\n",
		   unsigned(mdrivlib::MipiDsim::get_bit_clk_khz()),
		   unsigned(mdrivlib::MipiDsim::get_pms()),
		   unsigned(s.raw),
		   mdrivlib::Lcdif::is_running() ? "running" : "stopped");

#if defined(PROX_GPU)
	// The GPU: the GUI's flush (lvgl_display.hh) and the tests use it
	if (!init_gpu())
		printf("GPU: bring-up FAILED\n");
#endif
}

void run_aux_core(AuxCoreObjects const &objects) {
	start_display();

#ifdef PROX_GPU_TEST
	// The GPU draws in the rows above and below the GUI (which is in the middle of the screen)
	run_gpu_tests(StaticBuffers::framebuffer.data(),
				  ScreenBufferConf::width,
				  ScreenBufferConf::height,
				  (ScreenBufferConf::height - ScreenBufferConf::viewHeight) / 2);
#endif

	LvglDisplay lvgl_display;
	lvgl_display.init(StaticBuffers::framebuffer, StaticBuffers::lvgl_draw_buffer);

	// The RamDisk holds the assets and plugin files. It's big, so it's on the heap rather than in
	// .bss (which is cleared at startup)
	RamDiskOps ramdisk_ops{*new RamDrive};
	FatFileIO ramdisk{&ramdisk_ops, Volume::RamDisk};
	// libc file access (fopen, etc), used by modules for their assets
	Filesystem::init(ramdisk);

	PluginManager plugin_manager{objects.file_storage, ramdisk};
	Ui ui{lvgl_display,
		  StaticBuffers::sync_params,
		  objects.patch_playloader,
		  objects.file_storage,
		  objects.open_patch_manager,
		  objects.patch_mod_queue,
		  plugin_manager,
		  ramdisk};

	// USB, on the M7 (as on MP1's M4 and MP2's M33): the GUI reads the connection status it publishes, and we tell it
	// the USB settings that aren't the defaults
	usb_status_block = &StaticBuffers::usb_connection_status;

	if (auto role = ui.get_settings().usb_role_mode; role != UsbRoleMode::Auto) {
		while (!DeviceSettingsProxy::send_role_mode(role))
			;
	}
	if (auto mode = ui.get_settings().usb_device_mode; mode != UsbDeviceMode::MidiConsole) {
		while (!DeviceSettingsProxy::send_device_mode(mode))
			;
	}

	PluginAppInterface::Internal plugin_internal{ui.get_settings(), objects.open_patch_manager, ui.get_notify_queue()};
	PluginAppInterface plugin_interface{plugin_internal};
	plugin_interface.register_interface();

	// Unpacks the assets into the RamDisk, and registers the built-in modules' info
	AssetFS asset_fs{0};
	InternalPluginManager internal_plugin_manager{ramdisk, asset_fs};

	// Reads the patch's text displays etc. for the GUI when the audio asks (an SGI, enabled on this core). Must be
	// before any patch is loaded or audio starts. (MP1 and MP2's core 1 also plays modules: on prox, cores 2 and 3
	// do, see audio_cores.hh.)
	GuiElementsReader gui_elements_reader{objects.patch_player, ui};

	ui.preload_plugins(plugin_manager);

	// The modules' async tasks: this core's share (async_thread_control.cc)
	start_module_threads();

	ui.start();
	printf("GUI started. Navigate with the control encoder and Back button, or the console: arrows (or a/d) "
		   "turn, Enter clicks, Backspace is Back\n");

	// The developer drive (Developer Mode), as on MP1
	DevDrive dev_drive;
	DevDriveService dev_drive_service{
		dev_drive,
		plugin_manager,
		objects.patch_playloader,
		ui.get_notify_queue(),
		StaticBuffers::dev_drive_block,
		[&ui] { ui.release_plugin_objects(); },
		[&ui](std::span<char> file_data, std::string_view name) { return ui.play_patch_file(file_data, name); }};

	// Core 0 starts the audio
	aux_state.store(AuxState::Ready, std::memory_order_release);

	while (true) {
		ui.update();
		dev_drive_service.process(ui.get_settings().developer.enabled);
	}
}
} // namespace

bool start_aux_core(AuxCoreObjects const &objects, void (*idle)()) {
	if (!smp_enabled())
		printf("A53 core 0: SMPEN is not set, the cores' caches are not coherent!\n");

	aux_objects = &objects;

	if (auto err = mdrivlib::SecondaryCore::start(aux_core_startup); err != 0) {
		printf("A53 core 1: failed to start (%d)\n", int(err));
		return false;
	}

	for (auto start = HAL_GetTick(); aux_state.load(std::memory_order_acquire) == AuxState::NotStarted;) {
		if (idle)
			idle();
		if (HAL_GetTick() - start > 100) {
			printf("A53 core 1: did not start!\n");
			return false;
		}
	}

	// Preloading plugins can take a while
	while (aux_state.load(std::memory_order_acquire) != AuxState::Ready) {
		if (idle)
			idle();
	}

	return true;
}

} // namespace MetaModule

// Called by aux_core_startup on cores 1-3, after it enables its MMU, caches and GIC interface. Core 1 runs the GUI,
// cores 2 and 3 play audio (audio_cores.hh).
extern "C" void aux_main(uint64_t) {
	using namespace MetaModule;

	if (mdrivlib::get_core_id() != 1)
		run_audio_core();

	// Core 0 sends it on to the UART (console_drain.hh)
	if (A53Console::buffers_enabled())
		UartLog::use_buffer(&StaticBuffers::console_buffers[1]);

	// Core 0 is waiting for us to start, so it's not printing
	printf("A53 core 1: started%s\n", smp_enabled() ? "" : ", but SMPEN is not set!");

	aux_state.store(AuxState::Started, std::memory_order_release);

	run_aux_core(*aux_objects);
}
