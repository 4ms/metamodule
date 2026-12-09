#pragma once
#include "pr_dbg.hh"
#include "usbh_core.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <span>

namespace MetaModule
{

// USB hubs: devices behind a hub, each on its own host handle.
//
// The host library (ST's) runs one device per USBH_HandleTypeDef. The hub on the root port is the device on the root
// handle, and Hub is its class, which stays active. It powers the hub's ports, watches them (the hub's status
// endpoint), and enumerates each port's device on a child handle (hub_child, sharing the host controller: prox's
// core_m7/usbh_conf.cc): it resets the port and starts the child's enumeration (USBH_EnumerateBehindHub), which then
// selects the device's class as for a device on the root port. A device unplugged releases its child handle, without
// disturbing the others.
//
// One of those devices can be a hub too (one level: a hub behind that one is skipped). It runs the same class, on its
// child handle, and its devices get child handles from the same pool. One device is enumerated at a time, of all the
// hubs' (they all start at the default address). Each hub port's device gets its own address.
//
// Before each enumeration, prepare_device() gives the child handle the classes it may use (UsbHostManager: those not
// in use by another device, so a second device of a class is skipped), and this adds the hub class if the device
// could be the hub behind the root port's. A device that doesn't enumerate, or that no class can use, is tried a few
// times, then skipped until it's unplugged or replaced, or a device is unplugged (which can free a class). There are
// as many devices at once as child handles.
//
// The host controller's driver has to reach a device behind a hub: prox's does (core_m7/usbh_conf.cc). MP1's (full
// speed only) and MP2's (xHCI) would need more.
class HubHost {
public:
	static constexpr uint8_t HubClassCode = 0x09;

	// Gives a child handle the classes the next device may use: false if none
	using PrepareDevice = bool (*)(USBH_HandleTypeDef &child);

	HubHost(USBH_HandleTypeDef &usbhost, std::span<USBH_HandleTypeDef> children, PrepareDevice prepare_device)
		: usbhost{usbhost}
		, prepare_device{prepare_device} {
		for (auto i = 0u; i < slots.size() && i < children.size(); i++)
			slots[i].handle = &children[i];
	}

	// After USBH_Init() of the root handle
	void init() {
		reset();
		USBH_RegisterClass(&usbhost, &root_hub.class_ops);
	}

	// The host is stopping (the caller resets the child handles): forget everything
	void reset() {
		root_hub.forget();
		inner_hub.forget();
		for (auto &slot : slots) {
			slot.state = SlotState::Free;
			slot.hub = nullptr;
			slot.port = 0;
		}
	}

private:
	struct Hub;

	// A child handle, and the device on it
	enum class SlotState {
		Free,
		Enumerating,
		Running,
		Releasing, // until the child's state machine has processed the disconnection
	};
	struct Slot {
		USBH_HandleTypeDef *handle = nullptr;
		SlotState state = SlotState::Free;
		Hub *hub = nullptr; // the hub the device is on
		uint8_t port = 0;
		uint32_t since = 0;
	};

	static constexpr unsigned MaxDevices = 3;		 // (child handles: the hub behind a hub is one of them)
	static constexpr uint32_t EnumTimeoutMs = 10000; // until the device's class is running
	static constexpr unsigned MaxTries = 3;			 // for a device: then it's skipped

	// A hub: the root port's, or one behind it. Its class runs on the handle the hub is on.
	struct Hub {
		HubHost &host;
		const uint8_t level; // 0: on the root port, 1: behind that hub

		Hub(HubHost &host, uint8_t level)
			: host{host}
			, level{level} {
		}
		Hub(Hub const &) = delete;

		enum class State {
			Idle,
			GetHubDescriptor,
			PowerPorts,
			PowerWait,
			Watch, // polls the status endpoint, looks at changed ports, starts the next device
			Scan,  // a port's status
			ClearChanges,
			Debounce,
			DebounceCheck,
			ResetPort,
			WaitReset,
			RecoveryStart,
			Recovery,
		};
		State state = State::Idle;

		static constexpr uint8_t NoPipe = 0xFF;
		static constexpr uint32_t PollMs = 100;		// the hub's status endpoint
		static constexpr uint32_t DebounceMs = 100; // USB 2.0 9.1.2: TATTDB
		static constexpr uint32_t ResetTimeoutMs = 500;
		static constexpr uint32_t RecoveryMs = 20; // after the reset: TRSTRCY is 10ms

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
		static constexpr uint16_t ChangeConnection = 1u << 0;
		static constexpr uint16_t ChangeBits = 0x1F;

		// The hub's devices' addresses: 1 + port behind the root port's hub, 17 + port behind the other (the root
		// port's device is 1: USBH_DEVICE_ADDRESS)
		static constexpr uint8_t AddressesPerHub = 16;

		USBH_HandleTypeDef *usbh = nullptr; // the handle the hub is on (on_init())
		bool active = false;				// its class is running

		uint8_t hub_addr = 0;
		uint8_t hub_speed = 0;
		uint8_t num_ports = 0;
		uint32_t power_on_ms = 0;

		uint8_t port = 1; // the port being looked at
		uint16_t port_status = 0;
		uint16_t port_change = 0;
		uint16_t to_clear = 0;
		State after_clear = State::Idle;
		uint8_t device_speed = 0;
		Slot *next_slot = nullptr; // for the device being reset
		uint32_t timer = 0;

		// Bit n: port n
		uint32_t pending = 0;	// to look at (from the status endpoint)
		uint32_t connected = 0; // as last looked at
		uint32_t failed = 0;	// skipped
		std::array<uint8_t, AddressesPerHub> tries{};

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

		static Hub *self(USBH_HandleTypeDef *phost) {
			return static_cast<Hub *>(phost->pActiveClass->pData);
		}
		static USBH_StatusTypeDef init_cb(USBH_HandleTypeDef *phost) {
			return self(phost)->on_init(phost);
		}
		// The hub is gone (or its port restarts): so are its devices (the root port's hub's: all of them)
		static USBH_StatusTypeDef deinit_cb(USBH_HandleTypeDef *phost) {
			auto *hub = self(phost);
			hub->host.release_devices(hub->level == 0 ? nullptr : hub);
			hub->forget();
			return USBH_OK;
		}
		static USBH_StatusTypeDef requests_cb(USBH_HandleTypeDef *phost) {
			return self(phost)->on_requests();
		}
		static USBH_StatusTypeDef process_cb(USBH_HandleTypeDef *phost) {
			auto *hub = self(phost);
			// (The root port's hub runs as long as any device behind a hub does)
			if (hub->level == 0)
				hub->host.check_devices();
			hub->on_process();
			return USBH_OK;
		}
		static USBH_StatusTypeDef sof_cb(USBH_HandleTypeDef *) {
			return USBH_OK;
		}

		const char *name() const {
			return level == 0 ? "USB hub" : "USB hub 2";
		}

		void forget() {
			close_status_pipe();
			state = State::Idle;
			pending = 0;
			connected = 0;
			failed = 0;
			tries = {};
			next_slot = nullptr;
			if (host.resetting == this)
				host.resetting = nullptr;
			active = false;
		}

		uint32_t elapsed() const {
			return usbh->Timer - timer;
		}

		// A control request to the hub (its handle's control pipes have its address). USBH_BUSY until it's done.
		USBH_StatusTypeDef control(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t len) {
			if (usbh->RequestState == CMD_SEND) {
				usbh->Control.setup.b.bmRequestType = type;
				usbh->Control.setup.b.bRequest = request;
				usbh->Control.setup.b.wValue.w = value;
				usbh->Control.setup.b.wIndex.w = index;
				usbh->Control.setup.b.wLength.w = len;
			}
			return USBH_CtlReq(usbh, len ? ctl_buf : nullptr, len);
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

		USBH_StatusTypeDef on_init(USBH_HandleTypeDef *phost) {
			close_status_pipe();
			usbh = phost;
			state = State::Idle;

			auto itf = USBH_FindInterface(usbh, HubClassCode, 0xFF, 0xFF);
			if (itf >= USBH_MAX_NUM_INTERFACES)
				return USBH_FAIL;

			auto const &ep = usbh->device.CfgDesc.Itf_Desc[itf].Ep_Desc[0];
			if (!(ep.bEndpointAddress & 0x80) || (ep.bmAttributes & 0x03) != USBH_EP_INTERRUPT)
				return USBH_FAIL;

			hub_addr = usbh->device.address;
			hub_speed = usbh->device.speed;
			status_ep = ep.bEndpointAddress;
			status_len = uint8_t(std::clamp<unsigned>(ep.wMaxPacketSize, 1, sizeof status_buf));

			auto pipe = USBH_AllocPipe(usbh, status_ep);
			if (pipe >= USBH_MAX_PIPES_NBR)
				return USBH_FAIL;
			status_pipe = pipe;
			USBH_OpenPipe(usbh, status_pipe, status_ep, hub_addr, hub_speed, USBH_EP_INTERRUPT, status_len);
			USBH_LL_SetToggle(usbh, status_pipe, 0);

			state = State::GetHubDescriptor;
			active = true;
			return USBH_OK;
		}

		// The library's class request stage: the hub descriptor, and power to the ports
		USBH_StatusTypeDef on_requests() {
			USBH_StatusTypeDef res;

			switch (state) {
				case State::GetHubDescriptor:
					res = control(ReqTypeHubIn, GetDescriptor, HubDescriptor, 0, sizeof ctl_buf);
					if (res == USBH_OK) {
						num_ports = std::min<uint8_t>(ctl_buf[2], AddressesPerHub - 1);
						power_on_ms = std::max<uint32_t>(ctl_buf[5] * 2, 100);
						pr_info("%s: %u ports, %s speed\n",
								name(),
								num_ports,
								hub_speed == USBH_SPEED_HIGH ? "high" : "full");
						if (num_ports == 0)
							return USBH_FAIL;
						port = 1;
						state = State::PowerPorts;
					} else if (res != USBH_BUSY) {
						pr_err("%s: no hub descriptor\n", name());
						return USBH_FAIL;
					}
					break;

				case State::PowerPorts:
					res = control(ReqTypePortOut, SetFeature, PortPower, port, 0);
					if (res == USBH_OK) {
						if (++port > num_ports) {
							timer = usbh->Timer;
							state = State::PowerWait;
						}
					} else if (res != USBH_BUSY) {
						pr_err("%s: can't power port %u\n", name(), port);
						return USBH_FAIL;
					}
					break;

				case State::PowerWait:
					if (elapsed() >= power_on_ms) {
						// Look at every port once
						pending = ((1u << (num_ports + 1)) - 1) & ~1u;
						state = State::Watch;
						return USBH_OK;
					}
					break;

				default:
					return USBH_OK;
			}
			return USBH_BUSY;
		}

		// The library's class stage (the hub is running)
		void on_process() {
			USBH_StatusTypeDef res;

			switch (state) {
				case State::Watch:
					watch();
					break;

				case State::Scan:
					res = get_port_status();
					if (res == USBH_OK) {
						scanned();
						clear_changes_then(State::Watch);
					} else if (res != USBH_BUSY)
						state = State::Watch;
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
							rescan_port();
					} else if (res != USBH_BUSY)
						rescan_port();
					break;

				case State::ResetPort:
					res = control(ReqTypePortOut, SetFeature, PortReset, port, 0);
					if (res == USBH_OK) {
						timer = usbh->Timer;
						state = State::WaitReset;
					} else if (res != USBH_BUSY)
						rescan_port();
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
							pr_warn("%s: resetting port %u failed (status %04x)\n", name(), port, port_status);
							rescan_port();
						}
					} else if (res != USBH_BUSY)
						rescan_port();
					break;

				case State::RecoveryStart:
					timer = usbh->Timer;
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

		// Polls the status endpoint, looks at the ports that changed, and starts the next device
		void watch() {
			poll_status();

			if (pending) {
				port = uint8_t(std::countr_zero(pending));
				pending &= ~(1u << port);
				state = State::Scan;
				return;
			}

			// One device at a time, of all the hubs': the one being enumerated is at the default address
			if (!host.can_start_device())
				return;

			auto candidates = connected & ~failed & ~host.assigned_ports(this) & ~1u;
			while (candidates) {
				auto p = uint8_t(std::countr_zero(candidates));
				candidates &= ~(1u << p);
				if (tries[p] >= MaxTries) {
					pr_err("%s: can't use the device on port %u, skipping it while it's plugged in\n", name(), p);
					failed |= 1u << p;
					continue;
				}

				auto *slot = host.free_slot();
				if (!slot || !host.prepare(*slot, *this))
					return; // (waits for a device to be unplugged)

				port = p;
				next_slot = slot;
				host.resetting = this;
				timer = usbh->Timer;
				state = State::Debounce;
				return;
			}
		}

		void poll_status() {
			if (status_pipe == NoPipe)
				return;

			if (polling) {
				auto urb = USBH_LL_GetURBState(usbh, status_pipe);
				if (urb == USBH_URB_DONE) {
					polling = false;
					// The status change bitmap: bit 0 is the hub, bit n is port n
					uint32_t changes = status_buf[0] | (uint32_t(status_buf[1]) << 8);
					pending |= changes & ((1u << (num_ports + 1)) - 1) & ~1u;
				} else if (urb == USBH_URB_NOTREADY || urb == USBH_URB_NYET) {
					polling = false; // a NAK, on hosts that report them: ask again next time
				} else if (urb == USBH_URB_ERROR || urb == USBH_URB_STALL) {
					polling = false;
					pr_warn("%s: reading its status failed, restarting it\n", name());
					restart();
				}
			} else if (usbh->Timer - last_poll >= PollMs) {
				last_poll = usbh->Timer;
				USBH_InterruptReceiveData(usbh, status_buf, status_len, status_pipe);
				polling = true;
			}
		}

		// A port's status (Scan): a device unplugged or replaced releases its handle, and a new one gets its tries
		void scanned() {
			auto bit = 1u << port;
			bool is_connected = port_status & StatusConnection;
			bool replaced = port_change & ChangeConnection;

			if (is_connected)
				connected |= bit;
			else
				connected &= ~bit;

			if (auto *slot = host.slot_on(this, port)) {
				// Gone, replaced, or disabled by the hub (an error): the device on it has to start again
				if (!is_connected || replaced ||
					(slot->state == SlotState::Running && !(port_status & StatusEnable)))
				{
					pr_info("%s: device on port %u %s\n", name(), port, is_connected ? "reconnected" : "unplugged");
					host.release(*slot);
				}
			}

			if (!is_connected || replaced) {
				failed &= ~bit;
				tries[port] = 0;
			}
		}

		// The device being reset went away (or the hub didn't answer): look at its port again
		void rescan_port() {
			next_slot = nullptr;
			host.resetting = nullptr;
			pending |= 1u << port;
			state = State::Watch;
		}

		void hand_over() {
			const char *speeds[] = {"high", "full", "low"};
			auto *slot = next_slot;
			next_slot = nullptr;
			host.resetting = nullptr;
			state = State::Watch;
			if (!slot || slot->state != SlotState::Free)
				return;

			tries[port]++;
			pr_info("%s: %s speed device on port %u\n", name(), speeds[device_speed % 3], port);

			// A full or low speed device is reached through the nearest high speed hub's transaction translator: this
			// one's, or the one this hub is reached through (if any: the root handle's are 0)
			bool tt_here = hub_speed == USBH_SPEED_HIGH;
			uint8_t tt_hub_addr = tt_here ? hub_addr : usbh->device.tt_hub_addr;
			uint8_t tt_hub_port = tt_here ? port : usbh->device.tt_hub_port;

			slot->state = SlotState::Enumerating;
			slot->hub = this;
			slot->port = port;
			slot->since = host.usbhost.Timer;
			USBH_EnumerateBehindHub(
				slot->handle, uint8_t(1 + level * AddressesPerHub + port), device_speed, tt_hub_addr, tt_hub_port);
		}

		// Starts again from the hub: as a disconnect. On the root port, the hub is still connected, so the library
		// resets the port and enumerates the hub again. Behind a hub, the hub it's behind sees it stop, and tries it
		// again. (deinit_cb releases its devices first)
		void restart() {
			close_status_pipe();
			state = State::Idle;
			if (usbh->hub_child)
				USBH_LL_Disconnect(usbh);
			else
				usbh->device.is_disconnected = 1;
		}

		void close_status_pipe() {
			if (status_pipe != NoPipe && usbh) {
				USBH_ClosePipe(usbh, status_pipe);
				USBH_FreePipe(usbh, status_pipe);
			}
			status_pipe = NoPipe;
			polling = false;
		}
	};

	USBH_HandleTypeDef &usbhost;
	PrepareDevice prepare_device;
	std::array<Slot, MaxDevices> slots{};
	Hub root_hub{*this, 0};	  // on the root port
	Hub inner_hub{*this, 1};  // behind root_hub
	Hub *resetting = nullptr; // the hub resetting a port, for the next device

	bool can_start_device() const {
		if (resetting)
			return false;
		for (auto &slot : slots) {
			if (slot.state == SlotState::Enumerating || slot.state == SlotState::Releasing)
				return false;
		}
		return true;
	}

	// The classes the device on the slot's handle may use, and the hub's if it's behind the root port's hub and the
	// other hub is free
	bool prepare(Slot &slot, Hub &hub) {
		auto &child = *slot.handle;
		bool ok = prepare_device(child);
		if (&hub == &root_hub && !inner_hub.active) {
			USBH_RegisterClass(&child, &inner_hub.class_ops);
			ok = true;
		}
		return ok;
	}

	// Follows the child handles' state machines
	void check_devices() {
		for (auto &slot : slots) {
			auto &child = *slot.handle;

			switch (slot.state) {
				case SlotState::Enumerating:
					if (child.gState == HOST_CLASS) {
						slot.state = SlotState::Running;
						slot.hub->tries[slot.port] = 0;
					} else if (child.gState == HOST_ABORT_STATE || child.gState == HOST_IDLE ||
							   usbhost.Timer - slot.since > EnumTimeoutMs)
					{
						// (A failed enumeration retry goes back to idle)
						pr_warn("%s: can't use the device on port %u (try %u)\n",
								slot.hub->name(),
								slot.port,
								slot.hub->tries[slot.port]);
						release(slot);
					}
					break;

				case SlotState::Running:
					if (child.gState != HOST_CLASS) {
						pr_warn("%s: the device on port %u stopped\n", slot.hub->name(), slot.port);
						release(slot);
					}
					break;

				case SlotState::Releasing:
					if (child.gState == HOST_IDLE && !child.device.is_disconnected) {
						slot.state = SlotState::Free;
						slot.hub = nullptr;
						slot.port = 0;
					}
					break;

				case SlotState::Free:
					break;
			}
		}
	}

	// Disconnects the child handle's device (its state machine then deinits its class, and tells UsbHostManager)
	void release(Slot &slot) {
		if (slot.state == SlotState::Free)
			return;

		auto &child = *slot.handle;
		bool idle = child.gState == HOST_IDLE && !child.device.is_connected;
		if (!idle && !child.device.is_disconnected)
			USBH_LL_Disconnect(&child);

		// A device that was running frees its class: give the skipped ones another chance
		if (slot.state == SlotState::Running) {
			for (auto *hub : {&root_hub, &inner_hub}) {
				hub->failed = 0;
				hub->tries = {};
			}
		}
		slot.state = SlotState::Releasing;
	}

	// A hub's devices (nullptr: all)
	void release_devices(Hub *hub) {
		for (auto &slot : slots) {
			if (slot.state != SlotState::Free && (!hub || slot.hub == hub))
				release(slot);
		}
	}

	Slot *free_slot() {
		for (auto &slot : slots) {
			if (slot.state == SlotState::Free && slot.handle)
				return &slot;
		}
		return nullptr;
	}

	Slot *slot_on(Hub *hub, uint8_t p) {
		for (auto &slot : slots) {
			if (slot.state != SlotState::Free && slot.hub == hub && slot.port == p)
				return &slot;
		}
		return nullptr;
	}

	uint32_t assigned_ports(Hub *hub) const {
		uint32_t ports = 0;
		for (auto &slot : slots) {
			if (slot.state != SlotState::Free && slot.hub == hub)
				ports |= 1u << slot.port;
		}
		return ports;
	}
};

} // namespace MetaModule
