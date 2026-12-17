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
// - console: as on MP1 and MP2, we write our console output to a buffer in shared memory. The A53s send it on to the
//   main console (core_a53/console_drain.hh), since TF-A gives the M7 no access to it. Before that, and for faults,
//   we use our own UART (console.hh). When a computer opens the USB console, it gets them all instead.
// - USB: as MP1 and MP2, on the USB OTG1. The USB-C port controller decides the role (usb/usb_manager.hh). As a
//   device: MIDI + console (usbd_conf.cc). As a host: a MIDI device or a USB drive (usbh_conf.cc, on the controller's
//   EHCI side), as MP1 (one device, no hubs). Takes the USB settings from the GUI, and publishes the connection status
//   for it.
// - controls: USB MIDI to and from the patch, and the USB status, into the param blocks (panel_controls.hh).
// Next: the panel's controls (as MP2's PanelControls).

#include "console.hh"
#include "conf/screen_conf.hh"
#include "drivers/adv7535.hh"
#include "console/uart_log.hh"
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
	// Console: our printf() goes into our console buffer, which the A53s send on to the main console (UART2, which
	// we can't reach: see console.hh)
	//
	auto *console_buffers = index.console_buffers.get();
	std::array<ConcurrentBuffer *, NumConsoleBuffers> console_buffer_ptrs{
		&console_buffers[0], &console_buffers[1], &console_buffers[2]};
	UartLog::use_buffer(console_buffer_ptrs[2]);

#ifdef PROX_EVK
	//
	// Display: the EVK's DSI to HDMI adapter's bridge (ADV7535), on I2C2, which the USB-C port controller shares (so
	// before USB starts). The A53s run the rest of the display (core_a53/aux_core.cc).
	//
	{
		mdrivlib::I2CPeriph i2c{usb_tcpc_i2c_conf};
		mdrivlib::Adv7535 bridge{i2c};
		if (!bridge.probe()) {
			printf("M7: HDMI bridge (ADV7535) not found on I2C2\n");
		} else {
			bool ok = bridge.init(ScreenTiming, DsiLanes);
			printf("M7: HDMI bridge: rev %02x, chip id %04x, monitor %s, init %s\n",
				   bridge.get_revision(),
				   bridge.get_chip_id(),
				   bridge.hpd() ? "connected" : "not connected",
				   ok ? "OK" : "FAILED");
		}
	}
#endif

	//
	// USB
	//
#ifdef PROX_EVK
	static UsbManager usb{console_buffer_ptrs, *SharedMemoryS::ptrs.dev_drive_msgs};
	usb.start();
#else
	// The FUSB302 is on I2C4, which the A53s also use (codec): hold the bus whenever UsbManager may use it, as MP2's
	// M33. (Constructing it initializes the I2C peripheral.)
	auto &usb = [&]() -> UsbManager & {
		SharedI2CGuard i2c;
		static UsbManager usb{console_buffer_ptrs, *SharedMemoryS::ptrs.dev_drive_msgs};
		usb.start();
		return usb;
	}();
#endif

	//
	// Controls: so far, USB MIDI to and from the patch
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
	}
	printf("M7: SD card %s\n", sd.is_mounted() ? "mounted" : "not mounted");

	auto start = HAL_GetTick();
	static StorageMessages storage{usb.get_msc_fileio(), sd.get_fileio(), *SharedMemoryS::ptrs.icc_message};
	// The first scan of the volumes can be slow, so do it before the A53s make requests
	storage.process();
	printf("M7: patch storage ready (%lu ms)\n", (unsigned long)(HAL_GetTick() - start));

	// Modules' libc file access on the SD card and USB drive (fopen("sdc:/..."), etc), as MP1's M4
	static ModuleFSMessageHandler module_fs_messages{SharedMemoryS::ptrs.icc_modulefs_message_core0,
													 SharedMemoryS::ptrs.icc_modulefs_message_core1};

	// USB settings from the GUI, and the connection status for it (same as MP1's M4 and MP2's M33 main loops)
	static DeviceSettingsMessages device_settings{SharedMemoryS::ptrs.icc_device_settings_message};
	UsbConnection last_published_conn = UsbConnection::None;
	uint32_t last_published_info_seq = usb.get_device_info_seq();
	SharedMemoryS::ptrs.usb_connection_status->publish(usb.get_status());

	bool sd_was_mounted = sd.is_mounted();

#ifdef PROX_EVK
	bool hdmi_bridge_synced = false;
#endif

	while (true) {
		sd.process();
		storage.process();
		module_fs_messages.process();

#ifdef PROX_EVK
		// Once the A53s have the DSI stream running: restart the HDMI bridge's timing generator, so its line timing
		// starts in step with the stream. (Reset before the DSI clock runs, it came up with lines shifted on some
		// boots.)
		if (!hdmi_bridge_synced && index.display_started) {
			hdmi_bridge_synced = true;
			mdrivlib::Adv7535 bridge{usb.i2c()};
			printf("M7: HDMI bridge: timing generator restart %s\n",
				   bridge.restart_timing_generator() ? "OK" : "FAILED");
		}
#endif

		{
#ifndef PROX_EVK
			SharedI2CGuard i2c;
#endif
			usb.process();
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
