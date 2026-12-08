#pragma once
#include "pr_dbg.hh"
#include "usbh_core.h"
#include <algorithm>
#include <bit>
#include <cstdint>

namespace MetaModule
{

// USB hubs: one device behind a hub.
//
// The host library (ST's) runs one device at a time. So the hub's class enumerates the hub (the device on the root
// port), powers its ports, and looks at all of them. It takes the device on the lowest numbered port, resets that port
// and hands it to the library (USBH_EnumerateBehindHub), which enumerates the device through the hub and selects its
// class, as it does for a device on the root port. From then on, process() polls the hub's status endpoint. When any
// port changes (a device is plugged in or unplugged), it restarts the host from the hub (as for a disconnect: the root
// port's reset resets the hub), and the hub's class looks at the ports again. So plugging a device into the hub
// interrupts the one in use.
//
// A device that doesn't enumerate, or that no class supports, is tried a few times, then skipped (the next port's is
// used) until it's unplugged or replaced. Not supported: a hub behind a hub. The host controller's driver has to reach a device behind a hub
// (USBH_LL_OpenPipe): prox's does (core_m7/usbh_conf.cc). MP1's (full speed only) needs nothing more for full speed
// devices, but hasn't been tried. MP2's xHCI driver would need the device's route.
//
// For several devices at once (e.g. a MIDI device and a USB drive), each would need its own USBH_HandleTypeDef on the
// one controller, and this would enumerate every port's device on each restart.
class HubHost {
public:
	static constexpr uint8_t HubClassCode = 0x09;

	explicit HubHost(USBH_HandleTypeDef &usbhost)
		: usbhost{usbhost} {
	}

	// After USBH_Init()
	void init() {
		forget();
		USBH_RegisterClass(&usbhost, &class_ops);
	}

	// Main loop, after USBH_Process(): once the device is handed over, watches the hub's ports
	void process() {
		if (state != State::HandedOver || status_pipe == NoPipe)
			return;

		// The device didn't enumerate, or no class supports it: try again (choose_port() skips it after MaxHandovers
		// tries). Some devices show another device for a moment when they power up: an ESP32-S3's USB serial/JTAG,
		// before its firmware's own device (e.g. MIDI).
		if (usbhost.gState == HOST_ABORT_STATE) {
			pr_warn("USB hub: can't use the device on port %u (try %u)\n", port, handovers);
			restart();
			return;
		}

		// It's running: its tries start again
		if (usbhost.gState == HOST_CLASS)
			handovers = 0;

		if (polling) {
			auto urb = USBH_LL_GetURBState(&usbhost, status_pipe);
			if (urb == USBH_URB_DONE) {
				polling = false;
				// The status change bitmap: bit 0 is the hub, bit n is port n
				uint32_t changes = status_buf[0] | (uint32_t(status_buf[1]) << 8);
				if (changes & ~1u) {
					pr_info("USB hub: ports changed (%03x)\n", unsigned(changes));
					restart();
				}
			} else if (urb == USBH_URB_NOTREADY || urb == USBH_URB_NYET) {
				polling = false; // a NAK, on hosts that report them: ask again next time
			} else if (urb == USBH_URB_ERROR || urb == USBH_URB_STALL) {
				polling = false;
				pr_warn("USB hub: reading its status failed\n");
				restart();
			}
		} else if (usbhost.Timer - last_poll >= PollMs) {
			last_poll = usbhost.Timer;
			USBH_InterruptReceiveData(&usbhost, status_buf, status_len, status_pipe);
			polling = true;
		}
	}

	// The host reported a disconnection: of the hub (or the host stopped), or our restart() from it
	void disconnect() {
		if (restarting) {
			// Keep what we know about the ports: the hub is still there
			restarting = false;
			close_status_pipe();
			state = State::Idle;
		} else
			forget();
	}

private:
	USBH_HandleTypeDef &usbhost;

	enum class State {
		Idle,
		GetHubDescriptor,
		PowerPorts,
		PowerWait,
		Scan,		  // the port's status
		ClearChanges, // then its change bits, so the status endpoint only reports later changes
		ScanNext,
		ScanWait,
		Debounce,
		DebounceCheck,
		ResetPort,
		WaitReset,
		RecoveryStart,
		Recovery,
		HandedOver,
	};
	State state = State::Idle;

	static constexpr uint8_t NoPipe = 0xFF;
	static constexpr uint32_t PollMs = 100;		// the hub's status, after the handover
	static constexpr uint32_t ScanMs = 100;		// the ports, while none has a device
	static constexpr uint32_t DebounceMs = 100; // USB 2.0 9.1.2: TATTDB
	static constexpr uint32_t ResetTimeoutMs = 500;
	static constexpr uint32_t RecoveryMs = 20;	// after the reset: TRSTRCY is 10ms
	static constexpr unsigned MaxHandovers = 3; // tries for a device (each failure restarts from the hub)

	// Hub class requests (USB 2.0 11.24)
	static constexpr uint8_t ReqTypeHubIn = 0xA0;  // device to host, class, device
	static constexpr uint8_t ReqTypePortIn = 0xA3; // device to host, class, other (a port)
	static constexpr uint8_t ReqTypePortOut = 0x23;
	static constexpr uint8_t GetStatus = 0;
	static constexpr uint8_t ClearFeature = 1;
	static constexpr uint8_t SetFeature = 3;
	static constexpr uint8_t GetDescriptor = 6;
	static constexpr uint16_t HubDescriptor = 0x29 << 8;
	static constexpr uint16_t PortReset = 4;
	static constexpr uint16_t PortPower = 8;
	static constexpr uint16_t CPortConnection = 16; // wPortChange bit n is feature CPortConnection + n
	// wPortStatus
	static constexpr uint16_t StatusConnection = 1u << 0;
	static constexpr uint16_t StatusEnable = 1u << 1;
	static constexpr uint16_t StatusReset = 1u << 4;
	static constexpr uint16_t StatusLowSpeed = 1u << 9;
	static constexpr uint16_t StatusHighSpeed = 1u << 10;
	// wPortChange: connection, enable, suspend, over-current, reset
	static constexpr uint16_t ChangeBits = 0x1F;

	uint8_t hub_addr = 0;
	uint8_t hub_speed = 0;
	uint8_t num_ports = 0;
	uint32_t power_on_ms = 0;

	uint8_t port = 1; // the port being looked at, then the device's
	uint16_t port_status = 0;
	uint16_t port_change = 0;
	uint16_t to_clear = 0;
	State after_clear = State::Idle;
	uint8_t device_speed = 0;
	uint32_t timer = 0;

	// Bit n: port n. Kept through our restarts, forgotten when the hub is.
	uint32_t connected = 0;
	uint32_t failed = 0; // skipped while plugged in
	uint8_t tried_port = 0;
	unsigned handovers = 0; // to tried_port's device
	bool restarting = false;
	bool settled = false; // the ports have been scanned once since the hub was enumerated (and reset)

	uint8_t status_pipe = NoPipe;
	uint8_t status_ep = 0;
	uint8_t status_len = 1;
	bool polling = false;
	uint32_t last_poll = 0;

	alignas(4) uint8_t status_buf[8]{};
	alignas(4) uint8_t ctl_buf[16]{};

	USBH_ClassTypeDef class_ops = {
		"Hub",
		HubClassCode,
		init_cb,
		deinit_cb,
		requests_cb,
		process_cb,
		sof_cb,
		this,
		0, // any subclass
	};

	static HubHost *self(USBH_HandleTypeDef *phost) {
		return static_cast<HubHost *>(phost->pActiveClass->pData);
	}
	static USBH_StatusTypeDef init_cb(USBH_HandleTypeDef *phost) {
		return self(phost)->on_init();
	}
	static USBH_StatusTypeDef deinit_cb(USBH_HandleTypeDef *phost) {
		// (After on_init() refused a hub behind ours)
		if (self(phost)->is_hub_behind_hub())
			return USBH_OK;
		self(phost)->close_status_pipe();
		self(phost)->state = State::Idle;
		return USBH_OK;
	}
	static USBH_StatusTypeDef requests_cb(USBH_HandleTypeDef *phost) {
		return self(phost)->on_requests();
	}
	static USBH_StatusTypeDef process_cb(USBH_HandleTypeDef *phost) {
		self(phost)->on_process();
		return USBH_OK;
	}
	static USBH_StatusTypeDef sof_cb(USBH_HandleTypeDef *) {
		return USBH_OK;
	}

	void forget() {
		close_status_pipe();
		state = State::Idle;
		connected = 0;
		failed = 0;
		tried_port = 0;
		handovers = 0;
		restarting = false;
	}

	uint32_t elapsed() const {
		return usbhost.Timer - timer;
	}

	// A control request to the hub (the library's control pipes have its address). USBH_BUSY until it's done.
	USBH_StatusTypeDef control(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t len) {
		if (usbhost.RequestState == CMD_SEND) {
			usbhost.Control.setup.b.bmRequestType = type;
			usbhost.Control.setup.b.bRequest = request;
			usbhost.Control.setup.b.wValue.w = value;
			usbhost.Control.setup.b.wIndex.w = index;
			usbhost.Control.setup.b.wLength.w = len;
		}
		return USBH_CtlReq(&usbhost, len ? ctl_buf : nullptr, len);
	}

	USBH_StatusTypeDef get_port_status() {
		auto res = control(ReqTypePortIn, GetStatus, 0, port, 4);
		if (res == USBH_OK) {
			port_status = ctl_buf[0] | (ctl_buf[1] << 8);
			port_change = (ctl_buf[2] | (ctl_buf[3] << 8)) & ChangeBits;
		}
		return res;
	}

	void clear_changes_then(State next) {
		to_clear = port_change;
		after_clear = next;
		state = State::ClearChanges;
	}

	void scan_from_start() {
		port = 1;
		state = State::Scan;
	}

	// A hub behind our hub (some hubs have one inside, on a port), which the library offers to this class. Our hub's
	// state stays as it is (handed over), so process() sees the library give up on it and skips its port.
	bool is_hub_behind_hub() const {
		return usbhost.device.hub_addr != 0;
	}

	USBH_StatusTypeDef on_init() {
		if (is_hub_behind_hub()) {
			pr_warn("USB hub: a hub behind a hub isn't supported\n");
			return USBH_FAIL;
		}

		close_status_pipe();
		state = State::Idle;
		settled = false;

		auto itf =USBH_FindInterface(&usbhost, HubClassCode, 0xFF, 0xFF);
		if (itf >= USBH_MAX_NUM_INTERFACES)
			return USBH_FAIL;

		auto const &ep = usbhost.device.CfgDesc.Itf_Desc[itf].Ep_Desc[0];
		if (!(ep.bEndpointAddress & 0x80) || (ep.bmAttributes & 0x03) != USBH_EP_INTERRUPT)
			return USBH_FAIL;

		hub_addr = usbhost.device.address;
		hub_speed = usbhost.device.speed;
		status_ep = ep.bEndpointAddress;
		status_len = uint8_t(std::clamp<unsigned>(ep.wMaxPacketSize, 1, sizeof status_buf));

		auto pipe = USBH_AllocPipe(&usbhost, status_ep);
		if (pipe >= USBH_MAX_PIPES_NBR)
			return USBH_FAIL;
		status_pipe = pipe;
		USBH_OpenPipe(&usbhost, status_pipe, status_ep, hub_addr, hub_speed, USBH_EP_INTERRUPT, status_len);
		USBH_LL_SetToggle(&usbhost, status_pipe, 0);

		state = State::GetHubDescriptor;
		return USBH_OK;
	}

	// The library's class request stage: the hub descriptor, and power to the ports
	USBH_StatusTypeDef on_requests() {
		USBH_StatusTypeDef res;

		switch (state) {
			case State::GetHubDescriptor:
				res = control(ReqTypeHubIn, GetDescriptor, HubDescriptor, 0, sizeof ctl_buf);
				if (res == USBH_OK) {
					num_ports = std::min<uint8_t>(ctl_buf[2], 15);
					power_on_ms = std::max<uint32_t>(ctl_buf[5] * 2, 100);
					pr_info("USB hub: %u ports, %s speed\n", num_ports, hub_speed == USBH_SPEED_HIGH ? "high" : "full");
					if (num_ports == 0)
						return USBH_FAIL;
					port = 1;
					state = State::PowerPorts;
				} else if (res != USBH_BUSY) {
					pr_err("USB hub: no hub descriptor\n");
					return USBH_FAIL;
				}
				break;

			case State::PowerPorts:
				res = control(ReqTypePortOut, SetFeature, PortPower, port, 0);
				if (res == USBH_OK) {
					if (++port > num_ports) {
						timer = usbhost.Timer;
						state = State::PowerWait;
					}
				} else if (res != USBH_BUSY) {
					pr_err("USB hub: can't power port %u\n", port);
					return USBH_FAIL;
				}
				break;

			case State::PowerWait:
				if (elapsed() >= power_on_ms) {
					scan_from_start();
					return USBH_OK;
				}
				break;

			default:
				return USBH_OK;
		}
		return USBH_BUSY;
	}

	// After looking at every port: the lowest numbered one with a device we haven't given up on
	void choose_port() {
		failed &= connected; // (a device unplugged gets a new chance)

		while (true) {
			auto candidates = connected & ~failed & ~1u;
			if (!candidates) {
				port = 1;
				timer = usbhost.Timer;
				state = State::ScanWait;
				return;
			}

			port = uint8_t(std::countr_zero(candidates));
			if (port != tried_port) {
				tried_port = port;
				handovers = 0;
			}
			if (handovers < MaxHandovers)
				break;

			pr_err("USB hub: can't use the device on port %u, skipping it while it's plugged in\n", port);
			failed |= 1u << port;
		}

		timer = usbhost.Timer;
		state = State::Debounce;
	}

	// The library's class stage: looks at the ports, resets the chosen one, and hands it over
	void on_process() {
		USBH_StatusTypeDef res;

		switch (state) {
			case State::Scan:
				res = get_port_status();
				if (res == USBH_OK) {
					if (port_status & StatusConnection)
						connected |= 1u << port;
					else
						connected &= ~(1u << port);
					// A skipped port's device was replaced (unplugged and plugged in between two scans, or it
					// switched to another device): it gets a new chance. Not in the first scan after the hub's
					// reset, which sets every connected port's change.
					if (settled && (port_change & 1u) && (failed & (1u << port))) {
						failed &= ~(1u << port);
						if (port == tried_port)
							handovers = 0;
					}
					clear_changes_then(State::ScanNext);
				} else if (res != USBH_BUSY)
					state = State::ScanNext;
				break;

			case State::ClearChanges:
				if (!to_clear) {
					state = after_clear;
				} else {
					auto bit = std::countr_zero(to_clear);
					res = control(ReqTypePortOut, ClearFeature, uint16_t(CPortConnection + bit), port, 0);
					if (res != USBH_BUSY)
						to_clear &= ~(1u << bit);
				}
				break;

			case State::ScanNext:
				if (++port <= num_ports)
					state = State::Scan;
				else {
					settled = true;
					choose_port();
				}
				break;

			case State::ScanWait:
				if (elapsed() >= ScanMs)
					scan_from_start();
				break;

			case State::Debounce:
				if (elapsed() >= DebounceMs)
					state = State::DebounceCheck;
				break;

			case State::DebounceCheck:
				res = get_port_status();
				if (res == USBH_OK) {
					if (port_status & StatusConnection)
						state = State::ResetPort;
					else
						scan_from_start();
				} else if (res != USBH_BUSY)
					scan_from_start();
				break;

			case State::ResetPort:
				res = control(ReqTypePortOut, SetFeature, PortReset, port, 0);
				if (res == USBH_OK) {
					timer = usbhost.Timer;
					state = State::WaitReset;
				} else if (res != USBH_BUSY)
					scan_from_start();
				break;

			case State::WaitReset:
				res = get_port_status();
				if (res == USBH_OK) {
					if (!(port_status & StatusReset) && (port_status & StatusEnable)) {
						device_speed = (port_status & StatusHighSpeed) ? USBH_SPEED_HIGH :
									   (port_status & StatusLowSpeed)  ? USBH_SPEED_LOW :
																		 USBH_SPEED_FULL;
						clear_changes_then(State::RecoveryStart);
					} else if (!(port_status & StatusConnection) || elapsed() > ResetTimeoutMs) {
						pr_warn("USB hub: resetting port %u failed (status %04x)\n", port, port_status);
						scan_from_start();
					}
				} else if (res != USBH_BUSY)
					scan_from_start();
				break;

			case State::RecoveryStart:
				timer = usbhost.Timer;
				state = State::Recovery;
				break;

			case State::Recovery:
				if (elapsed() >= RecoveryMs)
					hand_over();
				break;

			default:
				break;
		}
	}

	void hand_over() {
		const char *speeds[] = {"high", "full", "low"};
		pr_info("USB hub: %s speed device on port %u\n", speeds[device_speed % 3], port);

		handovers++;
		state = State::HandedOver;
		polling = false;
		last_poll = usbhost.Timer;
		USBH_EnumerateBehindHub(&usbhost, hub_addr, port, hub_speed, device_speed);
	}

	// Starts again from the hub: as a disconnect, but the hub (on the root port) is still connected, so the library
	// resets the root port and enumerates the hub again
	void restart() {
		close_status_pipe();
		state = State::Idle;
		restarting = true;
		usbhost.device.is_disconnected = 1;
	}

	void close_status_pipe() {
		if (status_pipe != NoPipe) {
			USBH_ClosePipe(&usbhost, status_pipe);
			USBH_FreePipe(&usbhost, status_pipe);
			status_pipe = NoPipe;
		}
		polling = false;
	}
};

} // namespace MetaModule
