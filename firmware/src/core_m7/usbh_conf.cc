// The USB Host Library's low-level interface (USBH_LL_*): prox's version of MP1's src/usb/usbh_conf.cc, on mdrivlib's
// EHCI driver for the i.MX8MN's USB OTG1 (target/imx8mn/drivers/usb_hcd.h), which has the API of ST's HAL HCD. So this
// is MP1's, without its clock and PHY setup (the driver's HAL_HCD_MspInit() does that: drivers/usb_otg.hh).
//
// As on MP1, UsbManager (core_m7/usb/usb_manager.hh) owns the USB interrupt, and the library's state machine runs in
// the main loop (UsbHostManager::process()).

#include "drivers/usb_hcd.h"
#include "usbh_core.h"
#include "usbh_msc.h"

/*******************************************************************************
					   LL Driver Callbacks (HCD -> USB Host Library)
*******************************************************************************/

// Every 1ms
void HAL_HCD_SOF_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_IncTimer((USBH_HandleTypeDef *)hhcd->pData);
}

void HAL_HCD_Connect_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_Connect((USBH_HandleTypeDef *)hhcd->pData);
}

void HAL_HCD_Disconnect_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_Disconnect((USBH_HandleTypeDef *)hhcd->pData);
}

void HAL_HCD_PortEnabled_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_PortEnabled((USBH_HandleTypeDef *)hhcd->pData);
}

void HAL_HCD_PortDisabled_Callback(HCD_HandleTypeDef *hhcd) {
	USBH_LL_PortDisabled((USBH_HandleTypeDef *)hhcd->pData);
}

// MP1's channel statistics (USB_MIDI_MONITOR) count the DWC2's NAKs and retries, which the EHCI controller handles
// itself
void usbh_print_hc_stats() {
}

/*******************************************************************************
					   LL Driver Interface (USB Host Library --> HCD)
*******************************************************************************/

USBH_StatusTypeDef USBH_LL_Init(USBH_HandleTypeDef *phost) {
	if (HAL_HCD_Init((HCD_HandleTypeDef *)phost->pData) != HAL_OK) {
		return USBH_FAIL;
	}

	USBH_LL_SetTimer(phost, HAL_HCD_GetCurrentFrame((HCD_HandleTypeDef *)phost->pData));
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_DeInit(USBH_HandleTypeDef *phost) {
	HAL_HCD_DeInit((HCD_HandleTypeDef *)phost->pData);
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_Start(USBH_HandleTypeDef *phost) {
	HAL_HCD_Start((HCD_HandleTypeDef *)phost->pData);
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_Stop(USBH_HandleTypeDef *phost) {
	HAL_HCD_Stop((HCD_HandleTypeDef *)phost->pData);
	return USBH_OK;
}

USBH_SpeedTypeDef USBH_LL_GetSpeed(USBH_HandleTypeDef *phost) {
	switch (HAL_HCD_GetCurrentSpeed((HCD_HandleTypeDef *)phost->pData)) {
		case HCD_DEVICE_SPEED_HIGH:
			return USBH_SPEED_HIGH;
		case HCD_DEVICE_SPEED_LOW:
			return USBH_SPEED_LOW;
		default:
			return USBH_SPEED_FULL;
	}
}

USBH_StatusTypeDef USBH_LL_ResetPort(USBH_HandleTypeDef *phost) {
	HAL_HCD_ResetPort((HCD_HandleTypeDef *)phost->pData);
	return USBH_OK;
}

uint32_t USBH_LL_GetLastXferSize(USBH_HandleTypeDef *phost, uint8_t pipe) {
	return HAL_HCD_HC_GetXferCount((HCD_HandleTypeDef *)phost->pData, pipe);
}

USBH_StatusTypeDef USBH_LL_OpenPipe(USBH_HandleTypeDef *phost,
									uint8_t pipe,
									uint8_t epnum,
									uint8_t dev_address,
									uint8_t speed,
									uint8_t ep_type,
									uint16_t mps) {
	auto hhcd = (HCD_HandleTypeDef *)phost->pData;
	auto const &dev = phost->device;

	// A full or low speed device behind a high speed hub (usb/hub_host.hh) is reached through the hub's transaction
	// translator. Behind a full speed hub, everything is full speed, through the root port's, as without a hub.
	// (The hub's own pipes have its address.)
	bool behind_hub = dev.hub_addr != 0 && dev_address != dev.hub_addr;
	bool via_hub_tt = behind_hub && dev.hub_speed == USBH_SPEED_HIGH && speed != USBH_SPEED_HIGH;

	auto res = via_hub_tt ?
				   HAL_HCD_HC_InitTT(hhcd, pipe, epnum, dev_address, speed, ep_type, mps, dev.hub_addr, dev.hub_port) :
				   HAL_HCD_HC_Init(hhcd, pipe, epnum, dev_address, speed, ep_type, mps);
	return res == HAL_OK ? USBH_OK : USBH_FAIL;
}

USBH_StatusTypeDef USBH_LL_ClosePipe(USBH_HandleTypeDef *phost, uint8_t pipe) {
	HAL_HCD_HC_Halt((HCD_HandleTypeDef *)phost->pData, pipe);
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
	if (HAL_HCD_HC_SubmitRequest(
			(HCD_HandleTypeDef *)phost->pData, pipe, direction, ep_type, token, pbuff, length, do_ping) != HAL_OK)
		return USBH_FAIL;
	return USBH_OK;
}

USBH_URBStateTypeDef USBH_LL_GetURBState(USBH_HandleTypeDef *phost, uint8_t pipe) {
	return (USBH_URBStateTypeDef)HAL_HCD_HC_GetURBState((HCD_HandleTypeDef *)phost->pData, pipe);
}

// VBUS is UsbManager's (the USB-C controller's)
USBH_StatusTypeDef USBH_LL_DriverVBUS(USBH_HandleTypeDef *, uint8_t) {
	return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_SetToggle(USBH_HandleTypeDef *phost, uint8_t pipe, uint8_t toggle) {
	auto p_hhcd = (HCD_HandleTypeDef *)phost->pData;
	if (p_hhcd->hc[pipe].ep_is_in) {
		p_hhcd->hc[pipe].toggle_in = toggle;
	} else {
		p_hhcd->hc[pipe].toggle_out = toggle;
	}
	return USBH_OK;
}

uint8_t USBH_LL_GetToggle(USBH_HandleTypeDef *phost, uint8_t pipe) {
	auto p_hhcd = (HCD_HandleTypeDef *)phost->pData;
	return p_hhcd->hc[pipe].ep_is_in ? p_hhcd->hc[pipe].toggle_in : p_hhcd->hc[pipe].toggle_out;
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
