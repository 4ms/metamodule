// The USB Host Library's low-level interface (USBH_LL_*): prox's version of MP1's src/usb/usbh_conf.cc, on mdrivlib's
// EHCI driver for the i.MX8MN's USB OTG1 (target/imx8mn/drivers/usb_hcd.h), which has the API of ST's HAL HCD. So this
// is MP1's, without its clock and PHY setup (the driver's HAL_HCD_MspInit() does that: drivers/usb_otg.hh).
//
// As on MP1, UsbManager (core_m7/usb/usb_manager.hh) owns the USB interrupt, and the library's state machine runs in
// the main loop (UsbHostManager::process()).
//
// Several host handles share the controller: the root port's (id 0, whose hhcd->pData it is), and one for each device
// behind a hub, or behind a hub behind that one (hub_child: usb/hub_host.hh). Each handle has its own range of the controller's channels (its pipe n is
// channel ChannelRanges[id].base + n). The root port's events and the 1ms timer go to all of them.

#include "drivers/usb_hcd.h"
#include "usbh_core.h"
#include "usbh_msc.h"
#include <array>

namespace
{

struct ChannelRange {
	uint8_t base;
	uint8_t count;
};

// The root port's device (or a hub), and the devices behind hubs (one of them can be a hub): up to 5 pipes each
// (control in and out, and a MIDI device's three endpoints), and one to spare
constexpr std::array<ChannelRange, 4> ChannelRanges{{{0, 6}, {6, 6}, {12, 6}, {18, 6}}};
static_assert(ChannelRanges.back().base + ChannelRanges.back().count <= HCD_NUM_CHANNELS);

// The handles sharing the controller, by id (USBH_LL_Init)
std::array<USBH_HandleTypeDef *, ChannelRanges.size()> handles{};

HCD_HandleTypeDef *hcd(USBH_HandleTypeDef *phost) {
	return static_cast<HCD_HandleTypeDef *>(phost->pData);
}

// The controller's channel for a handle's pipe, or -1
int channel(USBH_HandleTypeDef *phost, uint8_t pipe) {
	if (phost->id >= ChannelRanges.size() || pipe >= ChannelRanges[phost->id].count)
		return -1;
	return ChannelRanges[phost->id].base + pipe;
}

USBH_HandleTypeDef *root(HCD_HandleTypeDef *hhcd) {
	return static_cast<USBH_HandleTypeDef *>(hhcd->pData);
}

template<typename F>
void for_each_child(F f) {
	for (auto *h : handles) {
		if (h && h->hub_child)
			f(h);
	}
}

} // namespace

/*******************************************************************************
					   LL Driver Callbacks (HCD -> USB Host Library)
*******************************************************************************/

// Every 1ms
void HAL_HCD_SOF_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_IncTimer(root(hhcd));
	for_each_child([](USBH_HandleTypeDef *h) { USBH_LL_IncTimer(h); });
}

void HAL_HCD_Connect_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_Connect(root(hhcd));
}

// The root port's device is gone, and with it any behind a hub: they're disconnected now (not when the hub's class
// notices), so a class waiting on its device stops (e.g. the MSC's reads)
void HAL_HCD_Disconnect_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_Disconnect(root(hhcd)); // (stops the controller first: the children's channels are closed)
	for_each_child([](USBH_HandleTypeDef *h) {
		bool idle = h->gState == HOST_IDLE && !h->device.is_connected;
		if (!idle && !h->device.is_disconnected)
			USBH_LL_Disconnect(h);
	});
}

void HAL_HCD_PortEnabled_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_PortEnabled(root(hhcd));
}

void HAL_HCD_PortDisabled_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_PortDisabled(root(hhcd));
}

// MP1's channel statistics (USB_MIDI_MONITOR) count the DWC2's NAKs and retries, which the EHCI controller handles
// itself
void usbh_print_hc_stats() {
}

/*******************************************************************************
					   LL Driver Interface (USB Host Library --> HCD)
*******************************************************************************/

USBH_StatusTypeDef USBH_LL_Init(USBH_HandleTypeDef *phost) {
	if (phost->id >= handles.size())
		return USBH_FAIL;
	handles[phost->id] = phost;

	// A hub's child shares the root handle's controller
	if (!phost->hub_child && HAL_HCD_Init(hcd(phost)) != HAL_OK)
		return USBH_FAIL;

	USBH_LL_SetTimer(phost, HAL_HCD_GetCurrentFrame(hcd(phost)));
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_DeInit(USBH_HandleTypeDef *phost) {
	if (!phost->hub_child)
		HAL_HCD_DeInit(hcd(phost));
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_Start(USBH_HandleTypeDef *phost) {
	if (!phost->hub_child)
		HAL_HCD_Start(hcd(phost));
	return USBH_OK;
}

// A hub's child: closes its channels (its device was unplugged, or the hub gave up on it)
USBH_StatusTypeDef USBH_LL_Stop(USBH_HandleTypeDef *phost) {
	if (!phost->hub_child) {
		HAL_HCD_Stop(hcd(phost));
	} else if (phost->id < ChannelRanges.size()) {
		auto range = ChannelRanges[phost->id];
		for (uint8_t ch = range.base; ch < range.base + range.count; ch++)
			HAL_HCD_HC_Halt(hcd(phost), ch);
	}
	return USBH_OK;
}

USBH_SpeedTypeDef USBH_LL_GetSpeed(USBH_HandleTypeDef *phost) {
	switch (HAL_HCD_GetCurrentSpeed(hcd(phost))) {
		case HCD_DEVICE_SPEED_HIGH:
			return USBH_SPEED_HIGH;
		case HCD_DEVICE_SPEED_LOW:
			return USBH_SPEED_LOW;
		default:
			return USBH_SPEED_FULL;
	}
}

// (The root port: a hub's class resets its own ports)
USBH_StatusTypeDef USBH_LL_ResetPort(USBH_HandleTypeDef *phost) {
	if (!phost->hub_child)
		HAL_HCD_ResetPort(hcd(phost));
	return USBH_OK;
}

uint32_t USBH_LL_GetLastXferSize(USBH_HandleTypeDef *phost, uint8_t pipe) {
	auto ch = channel(phost, pipe);
	return ch < 0 ? 0 : HAL_HCD_HC_GetXferCount(hcd(phost), ch);
}

// (The library asks this only after an OUT transfer ended in USBH_URB_NOTREADY, which the driver never reports: it
// retries NAKs, and resumes after transaction errors, itself)
USBH_StatusTypeDef USBH_LL_GetOutProgress(USBH_HandleTypeDef *phost, uint8_t pipe, uint32_t *acked) {
	auto ch = channel(phost, pipe);
	if (ch < 0)
		return USBH_FAIL;
	if (hcd(phost)->hc[ch].busy)
		return USBH_BUSY;
	*acked = HAL_HCD_HC_GetXferCount(hcd(phost), ch);
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_OpenPipe(USBH_HandleTypeDef *phost,
									uint8_t pipe,
									uint8_t epnum,
									uint8_t dev_address,
									uint8_t speed,
									uint8_t ep_type,
									uint16_t mps) {
	auto ch = channel(phost, pipe);
	if (ch < 0) {
		USBH_ErrLog("No host channel for pipe %u of handle %u", pipe, phost->id);
		return USBH_FAIL;
	}
	auto const &dev = phost->device;

	// A full or low speed device behind a high speed hub (usb/hub_host.hh) is reached through that hub's transaction
	// translator. Behind full speed hubs only, everything is full speed, through the root port's, as without a hub.
	bool via_hub_tt = dev.tt_hub_addr != 0 && speed != USBH_SPEED_HIGH;

	auto res =
		via_hub_tt ?
			HAL_HCD_HC_InitTT(hcd(phost), ch, epnum, dev_address, speed, ep_type, mps, dev.tt_hub_addr, dev.tt_hub_port) :
			HAL_HCD_HC_Init(hcd(phost), ch, epnum, dev_address, speed, ep_type, mps);
	return res == HAL_OK ? USBH_OK : USBH_FAIL;
}

USBH_StatusTypeDef USBH_LL_ClosePipe(USBH_HandleTypeDef *phost, uint8_t pipe) {
	auto ch = channel(phost, pipe);
	if (ch >= 0)
		HAL_HCD_HC_Halt(hcd(phost), ch);
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_SubmitURB(USBH_HandleTypeDef *phost,
									 uint8_t pipe,
									 uint8_t direction,
									 uint8_t ep_type,
									 uint8_t token,
									 uint8_t *pbuff,
									 uint16_t length,
									 uint8_t do_ping) {
	auto ch = channel(phost, pipe);
	if (ch < 0 ||
		HAL_HCD_HC_SubmitRequest(hcd(phost), ch, direction, ep_type, token, pbuff, length, do_ping) != HAL_OK)
		return USBH_FAIL;
	return USBH_OK;
}

USBH_URBStateTypeDef USBH_LL_GetURBState(USBH_HandleTypeDef *phost, uint8_t pipe) {
	auto ch = channel(phost, pipe);
	return ch < 0 ? USBH_URB_ERROR : (USBH_URBStateTypeDef)HAL_HCD_HC_GetURBState(hcd(phost), ch);
}

// VBUS is UsbManager's (the USB-C controller's)
USBH_StatusTypeDef USBH_LL_DriverVBUS(USBH_HandleTypeDef *, uint8_t) {
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_SetToggle(USBH_HandleTypeDef *phost, uint8_t pipe, uint8_t toggle) {
	auto ch = channel(phost, pipe);
	if (ch < 0)
		return USBH_FAIL;
	auto &hc = hcd(phost)->hc[ch];
	if (hc.ep_is_in) {
		hc.toggle_in = toggle;
	} else {
		hc.toggle_out = toggle;
	}
	return USBH_OK;
}

uint8_t USBH_LL_GetToggle(USBH_HandleTypeDef *phost, uint8_t pipe) {
	auto ch = channel(phost, pipe);
	if (ch < 0)
		return 0;
	auto &hc = hcd(phost)->hc[ch];
	return hc.ep_is_in ? hc.toggle_in : hc.toggle_out;
}

// The controller retries a NAKed transfer by itself (it never reports a NAK), so a pipe never waits in
// USBH_URB_NAK_WAIT: nothing to set up or re-activate
USBH_StatusTypeDef USBH_LL_ActivatePipe(USBH_HandleTypeDef *, uint8_t) {
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_SetNakWait(USBH_HandleTypeDef *, uint8_t, uint8_t) {
	return USBH_OK;
}

void USBH_Delay(uint32_t Delay) {
	HAL_Delay(Delay);
}

// The MSC class's handle: the only thing the library allocates (USBH_malloc, see usbh_conf.h)
void *msc_malloc(size_t sz) {
	static MSC_HandleTypeDef hmsc;
	if (sz == sizeof(MSC_HandleTypeDef))
		return &hmsc;
	else
		return nullptr;
}

void msc_free(void *) {
}
