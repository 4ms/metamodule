#pragma once
#include "conf/usb_conf.hh"
#include "console/concurrent_buffer.hh"
#include "console/pr_dbg.hh"
#include "core_intercom/shared_memory.hh"
#include "drivers/interrupt.hh"
#include "drivers/interrupt_control.hh"
#include "drivers/usb_otg.hh"
#include "usb/usb_connection.hh"
#include "usb/usb_device_manager.hh"
#include "usb/usb_role_mode.hh"

namespace MetaModule
{

// prox's version of MP1's UsbManager (src/usb/usb_manager.hh; found first in the M7's include path), with the same
// API, for the EVK: device only, as long as VBUS is present.
//
// MP1's UsbManager asks the FUSB302 (USB-C) whether to be the host or the device. The EVK's USB-C port has a PTN5110
// (TCPC) instead, which we leave in its power-on state: a sink (Rd). So a computer sees a device, and supplies VBUS,
// which the i.MX's PHY sees. When it does, we start the device (MIDI + console, as MP1 and MP2), and stop it when
// VBUS goes.
//
// TODO: on the p1 board, MP1's UsbManager (the FUSB302), and the host (the controller's EHCI side).
class UsbManager {
	UsbDeviceManager usb_device;

	bool running = false;
	bool vbus = false;
	uint32_t vbus_change_tm = 0;
	static constexpr uint32_t VbusDebounceMs = 100;

public:
	UsbManager(std::array<ConcurrentBuffer *, 3> console_buffers, DevDriveBlock &dev_drive_msgs)
		: usb_device{console_buffers, UsbDeviceMode::MidiConsole, dev_drive_msgs} {
	}

	void start() {
		// The controller's (and PHY's) registers can't be read until its clocks are on
		mdrivlib::UsbOtg1::init_clocks();

		mdrivlib::InterruptControl::disable_irq(UsbIRQn);
		mdrivlib::InterruptControl::set_irq_priority(UsbIRQn, 3, 0);
		mdrivlib::InterruptManager::register_isr(UsbIRQn, [] { HAL_PCD_IRQHandler(&hpcd); });

		pr_info("M7: USB: waiting for VBUS (device only)\n");
	}

	void process() {
		auto now = HAL_GetTick();

		bool vbus_now = mdrivlib::UsbOtg1::vbus_valid();
		if (vbus_now != vbus) {
			vbus = vbus_now;
			vbus_change_tm = now;
		}

		if (now - vbus_change_tm >= VbusDebounceMs) {
			if (vbus && !running) {
				pr_info("M7: USB: VBUS present, starting device\n");
				usb_device.start();
				mdrivlib::InterruptControl::enable_irq(UsbIRQn);
				running = true;

			} else if (!vbus && running) {
				pr_info("M7: USB: VBUS gone, stopping device\n");
				// Must disable IRQ first, before doing stop()
				mdrivlib::InterruptControl::disable_irq(UsbIRQn);
				usb_device.stop();
				running = false;
			}
		}

		if (running)
			usb_device.process();
	}

	void set_device_mode(UsbDeviceMode mode) {
		if (mode == UsbDeviceMode::Video)
			UsbVideoDevice::set_framebuffer(SharedMemoryS::ptrs.uvc_framebuffer);

		if (running)
			usb_device.set_mode(mode);
		else
			usb_device.set_mode_pending(mode);
	}

	// Only the device role, for now
	void set_role_mode(UsbRoleMode) {
	}

	UsbMidiDevice &get_midi_device() {
		return usb_device.midi;
	}

	bool is_drive_detected() {
		return false;
	}

	bool is_drive_mounted() {
		return false;
	}

	UsbConnection get_connection_status() {
		if (!running)
			return UsbConnection::None;

		if (usb_device.is_configured()) {
			switch (usb_device.mode) {
				case UsbDeviceMode::MidiConsole:
					// The SDK's UsbConnectionType has no composite entry, and MIDI
					// is the user-facing half of this mode
					return UsbConnection::DeviceMidiHost;
				case UsbDeviceMode::Video:
					return UsbConnection::DeviceVideoHost;
			}
		}
		return UsbConnection::DeviceWaiting;
	}

	UsbDeviceState get_status() {
		UsbDeviceState state_out{};
		state_out.status.connection = get_connection_status();
		return state_out;
	}

	// No host yet: nothing attached to us
	uint32_t get_device_info_seq() {
		return 0;
	}
};
} // namespace MetaModule
