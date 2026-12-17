#include "drivers/interrupt.hh"
#include "drivers/pin.hh"
#include "midi_host.hh"
#include "msc_host.hh"
#include "pr_dbg.hh"
#include "usb/usb_connection.hh"
#include "usbh_midi_jacks.hh"
#include <cstring>

// Defined in usbh_conf.cc: once-per-second host-channel event summary
void usbh_print_hc_stats();

class UsbHostManager {
private:
	mdrivlib::Pin src_enable;
	USBH_HandleTypeDef usbhost{};
	MidiHost midi_host{usbhost};
	MSCHost msc_host{usbhost, MetaModule::Volume::USB};

	// For access in C-style callback:
	static inline MidiHost *_midihost_instance;
	static inline MSCHost *_mschost_instance;

public:
	static inline HCD_HandleTypeDef hhcd;

	UsbHostManager(mdrivlib::PinDef enable_5v)
		: src_enable{enable_5v.gpio, enable_5v.pin, mdrivlib::PinMode::Output} {
		usbhost.pActiveClass = nullptr;
		for (auto &cls : usbhost.pClass) {
			cls = nullptr;
		}
		src_enable.low();
		_midihost_instance = &midi_host;
		_mschost_instance = &msc_host;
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

		auto err = USBH_Start(&usbhost);
		if (err != USBH_OK)
			pr_err("Error starting host\n");

		if (source_vbus) {
			src_enable.high();
			pr_trace("VBus high, starting host\n");
		}
		// HAL_Delay(500);
	}

	// True if the HCD has detected a device attached (D+ pull-up seen),
	// whether or not it has enumerated yet.
	bool is_device_attached() {
		return usbhost.device.is_connected;
	}

	// FIXME: Get rid of magic number!
	// Raw HPRT0 register (offset 0x440), for diagnostics: bit0 (PCSTS) is the
	// live electrical port connect status -- set iff a device pull-up is
	// present on D+/D-, regardless of interrupt handling.
	uint32_t read_port_status() {
		return *reinterpret_cast<volatile uint32_t *>(reinterpret_cast<uint32_t>(hhcd.Instance) + 0x440U);
	}

	void vbus_off() {
		src_enable.low();
		HAL_Delay(250);
	}

	void stop() {
		HAL_Delay(100);
		// If a class is still marked connected, the USBH state machine never got
		// to deliver HOST_USER_DISCONNECTION (a FUSB-initiated teardown can win
		// the race against USBH_Process seeing is_disconnected). Deliver it here
		// so the class hosts and the published device info don't go stale.
		if (connected_classcode != 0xFF)
			usbh_state_change_callback(&usbhost, HOST_USER_DISCONNECTION);
		USBH_Stop(&usbhost);
		usbhost.pData = nullptr;
		USBH_DeInit(&usbhost); //sets hhcd to NULL?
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
		midi_host.process();
		usbh_print_hc_stats();
	}

	static inline uint8_t connected_classcode = 0xFF;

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

		switch (id) {
			case HOST_USER_SELECT_CONFIGURATION:
				pr_trace("Select config\n");
				break;

			case HOST_USER_CONNECTION:
				pr_trace("Connected\n");
				break;

			case HOST_USER_CLASS_SELECTED: {
				connected_classcode = host.get_active_class_code();
				pr_trace("Class selected: %d\n", connected_classcode);
			} break;

			case HOST_USER_CLASS_ACTIVE: {
				connected_classcode = host.get_active_class_code();
				const char *classname = host.get_active_class_name();

				pr_trace("Class active: %.8s code %d\n", classname, connected_classcode);

				if (connected_classcode == AudioClassCode && !strcmp(classname, "MIDI")) {
					_midihost_instance->connect();
					auto mshandle = host.get_class_handle<MidiStreamingHandle>();
					if (!mshandle) {
						pr_err("Error, no MSHandle\n");
						return;
					}
					USBH_MIDI_Receive(phost, mshandle->rx_buffer, MidiStreamingBufferSize);
				}

				if (connected_classcode == USB_MSC_CLASS && !strcmp(classname, "MSC")) {
					pr_trace("MSC connected\n");
					_mschost_instance->connect();
				}

				connected_device = {};
				connected_device.status.vid = phost->device.DevDesc.idVendor;
				connected_device.status.pid = phost->device.DevDesc.idProduct;
				connected_device.device_name.manufacturer.copy((const char *)phost->device.Manufacturer);
				connected_device.device_name.product.copy((const char *)phost->device.Product);

				// For a MIDI device, the jack ids/names were collected during the
				// class-request phase (just before this callback fired). Copy them
				// out of the class handle into the device snapshot to publish.
				if (connected_classcode == AudioClassCode) {
					if (auto *ms = host.get_class_handle<MidiStreamingHandle>())
						copy_midi_jacks(ms->jacks, connected_device);
				}
				device_info_seq++;
			} break;

			case HOST_USER_DISCONNECTION: {
				pr_trace("Disconnected class code %d\n", connected_classcode);
				if (connected_classcode == AudioClassCode)
					_midihost_instance->disconnect();
				else if (connected_classcode == USB_MSC_CLASS)
					_mschost_instance->disconnect();
				else if (connected_classcode != 0xFF) // 0xFF: no class was active (e.g. a bounce during attach)
					pr_warn("Unknown disconnected class code %d\n", connected_classcode);
				connected_classcode = 0xFF;
				connected_device = {};
				device_info_seq++;
			} break;

			case HOST_USER_UNRECOVERED_ERROR:
				pr_err("USB Host Manager Error\n");
				break;
		}
	}

	void init_hhcd() {
		memset(&hhcd, 0, sizeof(HCD_HandleTypeDef));

		hhcd.Instance = USB_OTG_HS;
		hhcd.Init.Host_channels = 16;
		hhcd.Init.speed = HCD_SPEED_HIGH;
		hhcd.Init.dma_enable = USBH_OTG_DMA;
		hhcd.Init.phy_itface = USB_OTG_HS_EMBEDDED_PHY;
		hhcd.Init.Sof_enable = DISABLE;
		hhcd.Init.battery_charging_enable = ENABLE;
		hhcd.Init.lpm_enable = ENABLE;
		hhcd.Init.use_external_vbus = ENABLE;	 // Might only be used for ULPI?
		hhcd.Init.vbus_sensing_enable = DISABLE; // Doesn't seem to be used for hosts?
		hhcd.Init.low_power_enable = DISABLE;	 // Doesn't seem to be used?
		hhcd.Init.dev_endpoints = 0;			 // Not used for hosts?
		hhcd.Init.ep0_mps = EP_MPS_64;			 // Max packet size. Doesnt seem to be used?
		hhcd.Init.use_dedicated_ep1 = DISABLE;

		// Link The driver to the stack
		hhcd.pData = &usbhost;
		usbhost.pData = &hhcd;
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
		return connected_classcode == USB_MSC_CLASS;
	}

	bool is_msc_mounted() {
		return msc_host.is_mounted();
	}
};
