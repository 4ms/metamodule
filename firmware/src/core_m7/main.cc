// MetaModule prox Cortex-M7 firmware: MP2's M33 firmware (core_m33/main.cc) on the i.MX8MN's M7, as MP1's M4 runs
// patch storage, controls, USB and MIDI.
//
// Loaded and started by the A53s (core_a53/copro.hh), which have already set up the inter-core hardware (SEMA4 and
// the MU, see mdrivlib's target/imx8mn) and published the shared objects (shared_index.hh).
//
// So far:
// - storage: MP1's PatchStorage answers the A53s' FileStorageProxy requests (storage_messages.hh). Volumes: the SD
//   card, and the NOR flash (on FlexSPI: prox/drivers/qspi_flash_driver.hh). And as MP1's M4, the modules' libc file
//   access on the SD card and USB drive (fs/module_fs_message_handler.hh).
// - console: as on MP1 and MP2, all cores write their console output to buffers in shared memory, and we send them on
//   to the main console (UART2: console_drain.hh), or to the USB console when a computer opens it. Before that, and
//   for faults, we use our own UART (console.hh).
// - USB: as MP1 and MP2, on the USB OTG1. MP1's UsbManager (src/usb/usb_manager.hh) asks the FUSB302 (USB-C) which
//   role to take. As a device: MIDI + console + the developer drive (usbd_conf.cc). As a host: MIDI devices and USB
//   drives (usbh_conf.cc, on the controller's EHCI side). Takes the USB settings from the GUI, and publishes the
//   connection status for it.
// - controls: the panel's controls, USB MIDI to and from the patch, and the USB status, into the param blocks
//   (panel_controls.hh).

#include "console.hh"
#include "console/uart_log.hh"
#include "console_drain.hh"
#include "core_intercom/shared_i2c_lock.hh"
#include "core_intercom/shared_index.hh"
#include "core_intercom/shared_memory.hh"
#include "drivers/cache.hh"
#include "drivers/stm32xx.h"
#include "fs/fatfs/sd_host.hh"
#include "fs/module_fs_message_handler.hh"
#include "panel_controls.hh"
#include "storage_messages.hh"
#include "usb/device_settings_messages.hh"
#include "usb/usb_manager.hh"
#include <cstdio>
#include <cstring>

using namespace MetaModule;

// This core's view of MP1's shared-pointer table (see shared_index.hh). Here it's per-core, not shared: only the
// pointers this core uses are set.
MetaModule::SharedMemoryS::Ptrs MetaModule::SharedMemoryS::ptrs{};

namespace
{
// Not used yet (see conf/ramdisk_conf.hh), but PatchStorage needs one
RamDrive ramdrive;

} // namespace

extern "C" uint32_t SystemCoreClock;

int main() {
	M7Console::init();

	// Line-buffered, so lines from the cores don't interleave (see write.cc)
	setvbuf(stdout, nullptr, _IOLBF, 256);

	printf("M7: started at %u MHz\n", unsigned(SystemCoreClock / 1'000'000));

	// The A53s publish the shared objects before starting us
	auto &index = shared_index();
	if (index.magic != SharedIndex::ValidMagic) {
		printf("M7: shared memory index not valid! magic = %08lx\n", (unsigned long)index.magic);
		while (true)
			;
	}
	SharedMemoryS::ptrs.ramdrive = &ramdrive;
	SharedMemoryS::ptrs.icc_message = index.storage_message.get();
	SharedMemoryS::ptrs.dev_drive_msgs = index.dev_drive_msgs.get();
	SharedMemoryS::ptrs.icc_device_settings_message = index.device_settings_message.get();
	SharedMemoryS::ptrs.usb_connection_status = index.usb_connection_status.get();
	SharedMemoryS::ptrs.icc_modulefs_message_core0 = &index.module_fs_messages.get()[0];
	SharedMemoryS::ptrs.icc_modulefs_message_core1 = &index.module_fs_messages.get()[1];

	//
	// Console: our printf() goes into our console buffer, and we send all cores' buffers on to the main console
	// (UART2), once the A53s give it to us
	//
	auto *console_buffers = index.console_buffers.get();
	std::array<ConcurrentBuffer *, NumConsoleBuffers> console_buffer_ptrs{
		&console_buffers[0], &console_buffers[1], &console_buffers[2]};
	UartLog::use_buffer(console_buffer_ptrs[2]);
	static ConsoleDrain console_drain{console_buffer_ptrs};

	//
	// USB
	//
	// The FUSB302 is on I2C4, which the A53s also use (codec): hold the bus whenever UsbManager may use it, as MP2's
	// M33. (Constructing it initializes the I2C peripheral.)
	auto &usb = [&]() -> UsbManager & {
		SharedI2CGuard i2c;
		static UsbManager usb{console_buffer_ptrs, *SharedMemoryS::ptrs.dev_drive_msgs};
		usb.start();
		return usb;
	}();

	//
	// Controls: the panel, and USB MIDI to and from the patch
	//
	static PanelControls controls{*index.param_blocks.get()};
	controls.start();
	controls.start_midi(usb.get_midi_host(), usb.get_midi_device());

	//
	// Storage
	//
	// (Not on the stack, which is in the DTCM, where the SD card's DMA can't reach)
	static SDCardHost sd;

	// Give the SD card time to mount, so the first patch scan includes it
	for (auto start = HAL_GetTick(); HAL_GetTick() - start < 500;) {
		sd.process();
		console_drain.process();
	}
	printf("M7: SD card %s\n", sd.is_mounted() ? "mounted" : "not mounted");

	auto start = HAL_GetTick();
	static StorageMessages storage{usb.get_msc_fileio(), sd.get_fileio(), *SharedMemoryS::ptrs.icc_message};
	// The first scan of the volumes can be slow, so do it before the A53s make requests
	storage.process();
	printf("M7: patch storage ready (%lu ms)\n", (unsigned long)(HAL_GetTick() - start));

	// Modules' libc file access on the SD card and USB drive (fopen("sdc:/..."), etc), as MP1's M4
	static ModuleFSMessageHandler module_fs_messages{
		SharedMemoryS::ptrs.icc_modulefs_message_core0, SharedMemoryS::ptrs.icc_modulefs_message_core1, sd.get_ops()};

	// USB settings from the GUI, and the connection status for it (same as MP1's M4 and MP2's M33 main loops)
	static DeviceSettingsMessages device_settings{SharedMemoryS::ptrs.icc_device_settings_message};
	UsbConnection last_published_conn = UsbConnection::None;
	uint32_t last_published_info_seq = usb.get_device_info_seq();
	SharedMemoryS::ptrs.usb_connection_status->publish(usb.get_status());

	bool sd_was_mounted = sd.is_mounted();

	while (true) {
		console_drain.process();
		sd.process();
		storage.process();
		module_fs_messages.process();

		{
			SharedI2CGuard i2c;
			usb.process();
			controls.update_jack_sense(usb.i2c());
			auto ds_result = device_settings.process();
			if (ds_result.has_mode_change)
				usb.set_device_mode(ds_result.mode);
			if (ds_result.has_role_change)
				usb.set_role_mode(ds_result.role);
		}

		auto conn = usb.get_connection_status();
		controls.set_usb_connection(conn);
		controls.process();
		auto info_seq = usb.get_device_info_seq();
		if (conn != last_published_conn || info_seq != last_published_info_seq) {
			last_published_conn = conn;
			last_published_info_seq = info_seq;
			SharedMemoryS::ptrs.usb_connection_status->publish(usb.get_status());
		}

		if (sd.is_mounted() != sd_was_mounted) {
			sd_was_mounted = sd.is_mounted();
			printf("M7: SD card %s\n", sd_was_mounted ? "mounted" : "unmounted");
		}
	}
}
