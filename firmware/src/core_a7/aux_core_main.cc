#include "aux_core_player.hh"
#include "conf/hsem_conf.hh"
#include "core_a7/a7_shared_memory.hh"
#include "core_a7/dev_drive_service.hh"
#include "core_a7/device_settings_proxy.hh"
#include "core_intercom/shared_memory.hh"
#include "coreproc_plugin/async_thread_control.hh"
#include "debug.hh"
#include "drivers/hsem.hh"
#include "dynload/plugin_manager.hh"
#include "fs/dev_drive.hh"
#include "fs/norflash_layout.hh"
#include "fs/syscall/filesystem.hh"
#include "fw_update/auto_updater.hh"
#include "gui/ui.hh"
#include "internal_interface/plugin_app_if_internal.hh"
#include "internal_interface/plugin_app_interface.hh"
#include "internal_plugin_manager.hh"
#include "load_test/image_gen.hh"
#include "load_test/test_manager.hh"
#include "ramdisk_ops.hh"
#include "system/print_time.hh"
#include "uart_log.hh"
#include "usb/usb_status_reader.hh"

using FrameBufferT =
	std::array<lv_color_t, MetaModule::ScreenBufferConf::width * MetaModule::ScreenBufferConf::height / 4>;
static inline FrameBufferT framebuf1 alignas(64);
static inline FrameBufferT framebuf2 alignas(64);

extern "C" void aux_core_main() {
	using namespace MetaModule;
	using namespace mdrivlib;

	// Tell A7 we're not ready yet
	HWSemaphore<AuxCoreReady>::lock();

	// Wait for m4 core to be ready
	while (HWSemaphore<MainCoreReady>::is_locked() || HWSemaphore<M4CoreReady>::is_locked())
		;

	// This core's printf() is buffered and drained asynchronously by the M4
	UartLog::use_buffer(A7SharedMemoryS::ptrs.console_buffer);

	pr_info("A7 Core 2 starting\n");

	start_module_threads();

	UsbVideoBuffer::set_frame_buffer(SharedMemoryS::ptrs.uvc_framebuffer);

	// Point the A7-side USB status reader at the M4's published block, so the
	// Info page and plugin SDK can read the attached device's details.
	usb_status_block = SharedMemoryS::ptrs.usb_connection_status;

	LVGLDriver gui{MMDisplay::flush_to_screen, MMDisplay::read_input, MMDisplay::wait_cb, framebuf1, framebuf2};

	RamDiskOps ramdisk_ops{*A7SharedMemoryS::ptrs.ramdrive};
	FatFileIO ramdisk{&ramdisk_ops, Volume::RamDisk};

	DevDrive dev_drive;

	AssetFS asset_fs{AssetVolFlashOffset};
	Filesystem::init(ramdisk);
	auto &file_storage_proxy = *A7SharedMemoryS::ptrs.patch_storage;
	PluginManager plugin_manager{file_storage_proxy, ramdisk};
	PatchPlayLoader &patch_playloader{*A7SharedMemoryS::ptrs.patch_playloader};
	Ui ui{patch_playloader,
		  file_storage_proxy,
		  *A7SharedMemoryS::ptrs.open_patch_manager,
		  *A7SharedMemoryS::ptrs.sync_params,
		  *A7SharedMemoryS::ptrs.patch_mod_queue,
		  plugin_manager,
		  ramdisk};

	ui.set_wifi_live_block(SharedMemoryS::ptrs.wifi_live);

	auto usb_role_mode = ui.get_settings().usb_role_mode;
	if (usb_role_mode != UsbRoleMode::Auto) {
		while (!DeviceSettingsProxy::send_role_mode(usb_role_mode))
			;
	}

	// Tell the M4 which USB device class to present
	auto usb_device_mode = ui.get_settings().usb_device_mode;
	if (usb_device_mode != UsbDeviceMode::MidiConsole) {
		while (!DeviceSettingsProxy::send_device_mode(usb_device_mode))
			;
	}

	UsbVideoBuffer::set_mirroring(ui.get_settings().video.mirror);
	UsbVideoBuffer::enable(usb_device_mode == UsbDeviceMode::Video);

	ui.update_screen();
	ui.update_page();

	PluginAppInterface::Internal plugin_internal{
		ui.get_settings(), *A7SharedMemoryS::ptrs.open_patch_manager, ui.get_notify_queue()};
	PluginAppInterface plugin_interface{plugin_internal};
	plugin_interface.register_interface();

	InternalPluginManager internal_plugin_manager{ramdisk, asset_fs};
	if (!internal_plugin_manager.asset_fs_valid) {
		ui.notify_error("Graphic assets are corrupted!\nRe-install firmware.");
	}

	AuxPlayer aux_player{*A7SharedMemoryS::ptrs.patch_player, ui};

	// Wait for M4 to be ready (so USB and SD are available)
	while (mdrivlib::HWSemaphore<M4CoreReady>::is_locked())
		;

	hil_message("*ready\n");

	AutoUpdater::run(file_storage_proxy, ui);

	if (auto hil_params = CpuLoadTest::get_hil_test_params(file_storage_proxy); hil_params.run) {
		CpuLoadTest::run_hil_tests(file_storage_proxy, ui, plugin_manager, hil_params.brand, hil_params.plugins_only);
	}

	if (ModuleImageGen::should_run(file_storage_proxy)) {
		ModuleImageGen::run(file_storage_proxy, ui, plugin_manager, *A7SharedMemoryS::ptrs.open_patch_manager);
	}

	ui.preload_plugins(plugin_manager);

	if (auto leak_params = CpuLoadTest::get_leak_test_params(file_storage_proxy); leak_params.run) {
		CpuLoadTest::run_leak_test(file_storage_proxy, ui, leak_params);
	}

	if (CpuLoadTest::should_run_module_tests(file_storage_proxy)) {
		CpuLoadTest::run_module_tests(file_storage_proxy, ui);
	}

	// Signal that we're ready
	printf("A7 Core 2 initialized\n");
	print_time();

	HWSemaphore<AuxCoreReady>::unlock();

	// Wait for patch tests to be done
	while (mdrivlib::HWSemaphore<RunningPatchTests>::is_locked())
		;

	ui.load_initial_patch();

	DevDriveService dev_drive_service{dev_drive,
									  plugin_manager,
									  patch_playloader,
									  ui.get_notify_queue(),
									  *A7SharedMemoryS::ptrs.dev_drive_msgs,
									  [&ui] { ui.release_plugin_objects(); },
									  [&ui](std::span<char> file_data, std::string_view name) {
										  return ui.play_patch_file(file_data, name);
									  },
									  [&ui](std::string_view path) { return ui.load_patch_file(path); }};

	while (true) {
		ui.update_screen();
		ui.update_page();
		dev_drive_service.process(ui.get_settings().developer.enabled);
		__NOP();
	}
}
