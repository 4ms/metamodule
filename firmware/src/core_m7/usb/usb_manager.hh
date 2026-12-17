#pragma once

#ifndef PROX_EVK
// p1: MP1's UsbManager (src/usb/usb_manager.hh), as MP2's M33 runs it: the FUSB302 USB-C controller on I2C4 (shared
// with the A53s' codec: the M7's main loop holds SharedI2CGuard around it), and VBUS through USB_5V_ENABLE
// (conf/fusb30x_conf.hh). Its host and device are prox's (usb_host_manager.hh here: EHCI).
#include "../../usb/usb_manager.hh"

#else
#include "conf/usb_conf.hh"
#include "console/concurrent_buffer.hh"
#include "console/pr_dbg.hh"
#include "core_intercom/shared_memory.hh"
#include "drivers/i2c.hh"
#include "drivers/interrupt.hh"
#include "drivers/interrupt_control.hh"
#include "drivers/tcpci.hh"
#include "drivers/usb_otg.hh"
#include "usb/usb_connection.hh"
#include "usb/usb_device_manager.hh"
#include "usb/usb_host_manager.hh"
#include "usb/usb_role_mode.hh"
#include <cstdio>

namespace MetaModule
{

// The EVK's version of MP1's UsbManager (src/usb/usb_manager.hh; found first in the M7's include path), with the
// same API.
//
// MP1's UsbManager asks the FUSB302 (USB-C) whether to be the host or the device. The EVK's USB-C port has a PTN5110
// (a TCPCI port controller: drivers/tcpci.hh) instead, which does the same here: with a device attached (it presents
// Rd), we source VBUS and run the host (MP1's UsbHostManager: MIDI devices and USB drives, on the controller's EHCI
// side, core_m7/usb/usb_host_manager.hh). With a computer attached (Rp, and it supplies VBUS), we run the device (MIDI
// + console, as MP1 and MP2). The GUI's USB role setting picks dual role (toggling), host only, or device only.
//
// If the port controller doesn't answer, we're a device whenever VBUS is present (as the PHY sees it).
//
// Not MP1's: the data-role fallback for self-powered devices that act as a power source, USB Power Delivery.
class UsbManager {
	using TCPC = mdrivlib::TypeCPortController;
	using ConnectedState = TCPC::ConnectedState;

	UsbHostManager usb_host;
	UsbDeviceManager usb_device;

	mdrivlib::I2CPeriph tcpc_i2c{usb_tcpc_i2c_conf};
	// (VBUS counts if either the port controller or the PHY sees it)
	TCPC tcpc{tcpc_i2c, UsbTcpcDevAddr, [] { return mdrivlib::UsbOtg1::vbus_valid(); }};
	bool found_tcpc = false;

	ConnectedState state = ConnectedState::None;
	UsbRoleMode role_mode = UsbRoleMode::Auto;

	static constexpr uint32_t PollMs = 5;
	uint32_t last_poll_tm = 0;

	// Without the port controller: VBUS, debounced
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

		found_tcpc = tcpc.init();
		tcpc.set_debug(LOG_LEVEL >= 4); // (DEBUG: see M7_LOG_LEVEL)
		if (found_tcpc)
			printf("M7: USB-C port controller %04x:%04x\n", tcpc.get_vendor_id(), tcpc.get_product_id());
		else
			printf("M7: USB-C port controller not found: device only, while VBUS is present\n");

		usb_host.init();

		mdrivlib::InterruptControl::disable_irq(UsbIRQn);
		mdrivlib::InterruptControl::set_irq_priority(UsbIRQn, 3, 0);
		mdrivlib::InterruptManager::register_isr(UsbIRQn, [this] {
			if (state == ConnectedState::AsDevice)
				HAL_PCD_IRQHandler(&hpcd);
			else if (state == ConnectedState::AsHost)
				HAL_HCD_IRQHandler(&UsbHostManager::hhcd);
			else
				mdrivlib::InterruptControl::disable_irq(UsbIRQn);
		});

		start_polling_for_role();
	}

	void process() {
		if (auto now = HAL_GetTick(); now - last_poll_tm >= PollMs) {
			last_poll_tm = now;
			set_state(found_tcpc ? poll_tcpc() : poll_vbus());
		}

		if (state == ConnectedState::AsHost)
			usb_host.process();
		else if (state == ConnectedState::AsDevice)
			usb_device.process();
	}

	void set_device_mode(UsbDeviceMode mode) {
		if (mode == UsbDeviceMode::Video)
			UsbVideoDevice::set_framebuffer(SharedMemoryS::ptrs.uvc_framebuffer);

		if (state == ConnectedState::AsDevice)
			usb_device.set_mode(mode);
		else
			usb_device.set_mode_pending(mode);
	}

	// The USB-C role policy from the GUI. Auto = dual role (toggle); ForceHost = source only; ForceDevice = sink
	// only. If we're connected, it applies from the next disconnect.
	void set_role_mode(UsbRoleMode mode) {
		if (mode == role_mode)
			return;
		role_mode = mode;
		if (state == ConnectedState::None)
			start_polling_for_role();
	}

	// I2C2: the EVK's HDMI bridge shares it (core_m7/main.cc)
	mdrivlib::I2CPeriph &i2c() {
		return tcpc_i2c;
	}

	MidiHost &get_midi_host() {
		return usb_host.get_midi_host();
	}

	UsbMidiDevice &get_midi_device() {
		return usb_device.midi;
	}

	FatFileIO &get_msc_fileio() {
		return usb_host.get_msc_fileio();
	}

	bool is_drive_detected() {
		return state == ConnectedState::AsHost && usb_host.is_msc_connected();
	}

	bool is_drive_mounted() {
		return state == ConnectedState::AsHost && usb_host.is_msc_mounted();
	}

	UsbConnection get_connection_status() {
		if (state == ConnectedState::AsHost) {
			// A MIDI device and a drive both (behind a hub): the MIDI device, which get_status() describes
			if (usb_host.is_midi_connected())
				return UsbConnection::HostMidiDevice;
			if (usb_host.is_msc_connected())
				return UsbConnection::HostUsbDrive;
			return UsbConnection::HostSearching;
		}

		if (state == ConnectedState::AsDevice) {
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

		return UsbConnection::None;
	}

	UsbDeviceState get_status() {
		UsbDeviceState state_out = state == ConnectedState::AsHost ? usb_host.get_connected_device() : UsbDeviceState{};
		state_out.status.connection = get_connection_status();
		return state_out;
	}

	// Changes whenever the attached device's details are (re)captured or cleared
	uint32_t get_device_info_seq() {
		return usb_host.get_device_info_seq();
	}

private:
	ConnectedState poll_tcpc() {
		tcpc.process();
		return tcpc.get_state();
	}

	ConnectedState poll_vbus() {
		auto now = HAL_GetTick();
		bool vbus_now = mdrivlib::UsbOtg1::vbus_valid();
		if (vbus_now != vbus) {
			vbus = vbus_now;
			vbus_change_tm = now;
		}
		if (now - vbus_change_tm < VbusDebounceMs)
			return state;
		return vbus ? ConnectedState::AsDevice : ConnectedState::None;
	}

	// Same as MP1's UsbManager::handle_fusb_int()
	void set_state(ConnectedState newstate) {
		if (newstate == state)
			return;

		// Must disable IRQ first, before stopping
		mdrivlib::InterruptControl::disable_irq(UsbIRQn);

		if (state == ConnectedState::AsHost) {
			printf("M7: USB: stopping host\n");
			usb_host.stop();
		} else if (state == ConnectedState::AsDevice) {
			printf("M7: USB: stopping device\n");
			usb_device.stop();
		}

		state = newstate;

		if (state == ConnectedState::AsHost) {
			// (The port controller is sourcing VBUS)
			printf("M7: USB: a device is attached, starting host\n");
			usb_host.start(false);
			mdrivlib::InterruptControl::enable_irq(UsbIRQn);

		} else if (state == ConnectedState::AsDevice) {
			printf("M7: USB: a host is attached, starting device\n");
			usb_device.start();
			mdrivlib::InterruptControl::enable_irq(UsbIRQn);

		} else {
			if (found_tcpc)
				start_polling_for_role();
		}
	}

	void start_polling_for_role() {
		if (!found_tcpc)
			return;

		switch (role_mode) {
			case UsbRoleMode::ForceHost:
				printf("M7: USB: host only (source)\n");
				tcpc.start(TCPC::Policy::SourceOnly);
				break;
			case UsbRoleMode::ForceDevice:
				printf("M7: USB: device only (sink)\n");
				tcpc.start(TCPC::Policy::SinkOnly);
				break;
			case UsbRoleMode::Auto:
			default:
				tcpc.start(TCPC::Policy::DualRole);
				break;
		}
	}
};
} // namespace MetaModule
#endif
