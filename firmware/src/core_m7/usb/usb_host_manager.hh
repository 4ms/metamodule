#pragma once
#include "drivers/interrupt.hh"
#include "drivers/pin.hh"
#include "drivers/usb_hcd.h"
#include "hub_host.hh"
#include "midi_host.hh"
#include "msc_host.hh"
#include "pr_dbg.hh"
#include "usb/usb_connection.hh"
#include "usbh_midi_jacks.hh"
#include <algorithm>
#include <array>
#include <cstring>

// Defined in usbh_conf.cc: once-per-second host-channel event summary
void usbh_print_hc_stats();

// prox's version of MP1's src/usb/usb_host_manager.hh (found first in the M7's include path), so MP1's MIDI and USB
// drive class drivers run unchanged, on mdrivlib's EHCI driver (drivers/usb_hcd.h). The differences:
// - VBUS: on p1, a 5V enable pin (the TPS22919 load switch), as MP1's and MP2's: start() and vbus_off() switch it.
//   On the EVK there's none: the USB-C controller (PTN5110) switches VBUS, and UsbManager tells it to
//   (core_m7/usb/usb_manager.hh).
// - init_hhcd(): the EHCI driver's settings.
// - read_port_status(): EHCI's PORTSC1 (CCS, bit 0, is the connect status, as the DWC2's HPRT's PCSTS).
// - Devices behind a hub (usb/hub_host.hh): one MIDI device and one USB drive at once, and a hub they can be behind,
//   each on its own host handle (hub_devices), which share the EHCI driver with the root port's (usbh_conf.cc). The
//   MIDI host and the drive use the handle their device is on. The published device (get_connected_device()) is the
//   MIDI device if there's one.
class UsbHostManager {
private:
	static constexpr unsigned NumHubDevices = 3; // a MIDI device, a drive, and a hub behind the root port's
	static constexpr unsigned NumHandles = 1 + NumHubDevices; // (the ids: the root port's is 0)

	USBH_HandleTypeDef usbhost{}; // the root port's device: a MIDI device, a drive, or a hub
	std::array<USBH_HandleTypeDef, NumHubDevices> hub_devices{};
	MidiHost midi_host{usbhost};
	MSCHost msc_host{usbhost, MetaModule::Volume::USB};
	MetaModule::HubHost hub_host{usbhost, hub_devices, prepare_hub_device};

	// For access in C-style callback:
	static inline MidiHost *_midihost_instance;
	static inline MSCHost *_mschost_instance;
	static inline USBH_HandleTypeDef *_root_instance;

	// Each handle's class (from its selection until its disconnection: 0xFF for none), and its device
	static inline std::array<uint8_t, NumHandles> active_class = [] {
		std::array<uint8_t, NumHandles> a;
		a.fill(0xFF);
		return a;
	}();
	static inline std::array<bool, NumHandles> device_active{};
	static inline std::array<MetaModule::UsbDeviceState, NumHandles> device_states{};

	mdrivlib::Pin src_enable; // VBUS (none on the EVK)

public:
	static inline HCD_HandleTypeDef hhcd;

	// enable_5v: VBUS's load switch, active high (p1). None ({}) on the EVK.
	explicit UsbHostManager(mdrivlib::PinDef enable_5v = {}) {
		if (enable_5v.is_gpio()) {
			src_enable = mdrivlib::Pin{enable_5v, mdrivlib::PinMode::Input};
			src_enable.low();
			src_enable.init(mdrivlib::PinMode::Output);
		}
		usbhost.pActiveClass = nullptr;
		for (auto &cls : usbhost.pClass) {
			cls = nullptr;
		}
		_midihost_instance = &midi_host;
		_mschost_instance = &msc_host;
		_root_instance = &usbhost;
	}

	void init() {
		init_hhcd();
	}

	// source_vbus = false starts the host stack without enabling our 5V
	// source. Used for the data-role fallback against non-compliant
	// self-powered devices that present Rp and source VBUS themselves --
	// driving our own VBUS against theirs must be avoided.
	//
	// Note: a "soft" host start (skipping HAL_HCD_MspInit's USBO force-reset
	// by pre-marking hhcd READY) was tried and does NOT work: the port powers
	// up but never detects device pull-ups. The OTG core needs the reset to
	// become a functional host after running as a device. Resetting with the
	// partner's VBUS hot is fine (device re-connects do it routinely).
	void start(bool source_vbus = true) {
		init_hhcd();

		auto status = USBH_Init(&usbhost, usbh_state_change_callback, 0);
		if (status != USBH_OK) {
			pr_err("Error init USB Host: %d\n", status);
			return;
		}
		midi_host.init();
		msc_host.init();
		hub_host.init();

		// The hub's devices' handles: their classes are given for each device (prepare_hub_device())
		for (auto i = 0u; i < hub_devices.size(); i++) {
			hub_devices[i].hub_child = 1;
			if (USBH_Init(&hub_devices[i], usbh_state_change_callback, uint8_t(1 + i)) != USBH_OK)
				pr_err("Error init USB Host for hub devices\n");
		}

		auto err = USBH_Start(&usbhost);
		if (err != USBH_OK)
			pr_err("Error starting host\n");

		if (source_vbus && src_enable.def.is_gpio())
			src_enable.high();
	}

	// True if the HCD has detected a device attached (D+ pull-up seen),
	// whether or not it has enumerated yet.
	bool is_device_attached() {
		return usbhost.device.is_connected;
	}

	// PORTSC1, for diagnostics: bit0 (CCS) is the live connect status
	uint32_t read_port_status() {
		return hhcd.Instance->PORTSC1;
	}

	void vbus_off() {
		if (src_enable.def.is_gpio()) {
			src_enable.low();
			HAL_Delay(250);
		}
	}

	void stop() {
		HAL_Delay(100);
		// If a class is still marked connected, the USBH state machine never got
		// to deliver HOST_USER_DISCONNECTION (a FUSB-initiated teardown can win
		// the race against USBH_Process seeing is_disconnected). Deliver it here
		// so the class hosts and the published device info don't go stale.
		for (auto *h : all_handles()) {
			if (active_class[h->id] != 0xFF)
				usbh_state_change_callback(h, HOST_USER_DISCONNECTION);
		}
		hub_host.reset();
		USBH_Stop(&usbhost);
		for (auto *h : all_handles()) {
			h->pData = nullptr;
			USBH_DeInit(h); //sets hhcd to NULL?
		}
	}

	// Debug aid: snapshot the USBH library state machine (used by the
	// USB_ATTACH_CYCLE_TEST harness on a failed attach)
	void print_state_debug() {
		printf("[usbh] gState=%d Enum=%d Req=%d Ctl.state=%d Ctl.err=%u Timeout=%u PortEnabled=%u RstCnt=%u\n",
			   (int)usbhost.gState,
			   (int)usbhost.EnumState,
			   (int)usbhost.RequestState,
			   (int)usbhost.Control.state,
			   (unsigned)usbhost.Control.errorcount,
			   (unsigned)usbhost.Timeout,
			   (unsigned)usbhost.device.PortEnabled,
			   (unsigned)usbhost.device.RstCnt);
	}

	void process() {
		USBH_Process(&usbhost);
		for (auto &h : hub_devices)
			USBH_Process(&h);
		midi_host.process();
		usbh_print_hc_stats();
	}

	// The published device: the MIDI device if there's one, else the drive, else whatever is on the root port (e.g. a
	// hub with nothing usable behind it)
	static inline MetaModule::UsbDeviceState connected_device{};

	// Bumped each time connected_device is (re)captured or cleared.
	static inline uint32_t device_info_seq = 0;

	MetaModule::UsbDeviceState const &get_connected_device() const {
		return connected_device;
	}

	uint32_t get_device_info_seq() const {
		return device_info_seq;
	}

	static void usbh_state_change_callback(USBH_HandleTypeDef *phost, uint8_t id) {
		USBHostHelper host{phost};
		auto h = phost->id;
		if (h >= NumHandles)
			return;

		switch (id) {
			case HOST_USER_SELECT_CONFIGURATION:
				pr_trace("Select config\n");
				break;

			case HOST_USER_CONNECTION:
				pr_trace("Connected\n");
				break;

			case HOST_USER_CLASS_SELECTED: {
				active_class[h] = host.get_active_class_code();
				pr_trace("Class selected: %d (handle %u)\n", active_class[h], h);
			} break;

			case HOST_USER_CLASS_ACTIVE: {
				auto classcode = host.get_active_class_code();
				active_class[h] = classcode;
				const char *classname = host.get_active_class_name();

				pr_trace("Class active: %.8s code %d (handle %u)\n", classname, classcode, h);

				if (classcode == AudioClassCode && !strcmp(classname, "MIDI")) {
					_midihost_instance->connect(phost);
					auto mshandle = host.get_class_handle<MidiStreamingHandle>();
					if (!mshandle) {
						pr_err("Error, no MSHandle\n");
						return;
					}
					USBH_MIDI_Receive(phost, mshandle->rx_buffer, MidiStreamingBufferSize);
				}

				if (classcode == USB_MSC_CLASS && !strcmp(classname, "MSC")) {
					pr_trace("MSC connected\n");
					_mschost_instance->connect(phost);
				}

				auto &device = device_states[h];
				device = {};
				device.status.vid = phost->device.DevDesc.idVendor;
				device.status.pid = phost->device.DevDesc.idProduct;
				device.device_name.manufacturer.copy((const char *)phost->device.Manufacturer);
				device.device_name.product.copy((const char *)phost->device.Product);

				// For a MIDI device, the jack ids/names were collected during the
				// class-request phase (just before this callback fired). Copy them
				// out of the class handle into the device snapshot to publish.
				if (classcode == AudioClassCode) {
					if (auto *ms = host.get_class_handle<MidiStreamingHandle>())
						copy_midi_jacks(ms->jacks, device);
				}
				device_active[h] = true;
				publish_device();
			} break;

			case HOST_USER_DISCONNECTION: {
				auto classcode = active_class[h];
				pr_trace("Disconnected class code %d (handle %u)\n", classcode, h);
				if (classcode == AudioClassCode)
					_midihost_instance->disconnect();
				else if (classcode == USB_MSC_CLASS)
					_mschost_instance->disconnect();
				else if (classcode == MetaModule::HubHost::HubClassCode) {
					// The hub: its class releases the devices behind it (each disconnects on its own handle)
				} else if (classcode != 0xFF) // 0xFF: no class was active (e.g. a bounce during attach)
					pr_warn("Unknown disconnected class code %d\n", classcode);
				active_class[h] = 0xFF;
				device_active[h] = false;
				device_states[h] = {};
				publish_device();
			} break;

			case HOST_USER_UNRECOVERED_ERROR:
				pr_err("USB Host Manager Error\n");
				break;
		}
	}

	// A device behind a hub is about to be enumerated on a child handle: the classes it may use are the root
	// handle's (but the hub's: HubHost adds the one it may use), except those another device is using (one device
	// per class)
	static bool prepare_hub_device(USBH_HandleTypeDef &child) {
		child.ClassNumber = 0;
		std::ranges::fill(child.pClass, nullptr);

		auto &root = *_root_instance;
		for (auto i = 0u; i < root.ClassNumber; i++) {
			auto *cls = root.pClass[i];
			if (!cls || cls->ClassCode == MetaModule::HubHost::HubClassCode)
				continue;
			if (std::ranges::find(active_class, cls->ClassCode) != active_class.end())
				continue;
			USBH_RegisterClass(&child, cls);
		}
		return child.ClassNumber > 0;
	}

	static void publish_device() {
		auto rank = [](unsigned h) {
			if (!device_active[h])
				return 0;
			return active_class[h] == AudioClassCode ? 3 : active_class[h] == USB_MSC_CLASS ? 2 : 1;
		};
		unsigned best = 0;
		for (auto h = 1u; h < NumHandles; h++) {
			if (rank(h) > rank(best))
				best = h;
		}
		connected_device = rank(best) ? device_states[best] : MetaModule::UsbDeviceState{};
		device_info_seq++;
	}

	std::array<USBH_HandleTypeDef *, NumHandles> all_handles() {
		std::array<USBH_HandleTypeDef *, NumHandles> handles{&usbhost};
		for (auto i = 0u; i < hub_devices.size(); i++)
			handles[1 + i] = &hub_devices[i];
		return handles;
	}

	void init_hhcd() {
		memset(&hhcd, 0, sizeof(HCD_HandleTypeDef));

		hhcd.Instance = USB_OTG1;
		hhcd.Init.Host_channels = HCD_NUM_CHANNELS;
		hhcd.Init.speed = HCD_SPEED_HIGH;
		hhcd.Init.dma_enable = DISABLE; // (it does DMA, but from its own bounce buffers: any buffer will do)

		// Link The driver to the stack (the root port's handle), and the handles to the driver
		hhcd.pData = &usbhost;
		for (auto *h : all_handles())
			h->pData = &hhcd;
	}

	MidiHost &get_midi_host() {
		return midi_host;
	}

	bool is_midi_connected() {
		return midi_host.is_connected();
	}

	FatFileIO &get_msc_fileio() {
		return msc_host.get_fileio();
	}

	bool is_msc_connected() {
		return std::ranges::find(active_class, USB_MSC_CLASS) != active_class.end();
	}

	bool is_msc_mounted() {
		return msc_host.is_mounted();
	}
};
