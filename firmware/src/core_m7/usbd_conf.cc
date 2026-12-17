// prox's version of MP2's core_m33/usbd_conf.cc: the USB Device Library's low-level interface, on the i.MX8MN's
// USB OTG1 (ChipIdea), with mdrivlib's HAL-PCD-like driver for it (target/imx8mn/drivers/usb_pcd.h).
//
// As on MP2:
// - The controller always uses DMA, and keeps its queue heads and transfer descriptors in hpcd: so hpcd and the class
//   handles are in .dma_nc, which isn't cached (see system_init.cc).
// - OUT data is received into a per-endpoint buffer in .dma_nc, and copied to the class's buffer when it arrives (our
//   own memory is cached, write-through, so the DMA'd data could be hidden by stale cache lines).
// Unlike MP2:
// - IN data needs no cache cleaning (our memory is write-through), but the controller can't reach the M7's TCMs (our
//   stack): IN data there is copied to a per-endpoint buffer in .dma_nc.
// - The clocks, PHY and controller reset are mdrivlib::UsbOtg1's (drivers/usb_otg.hh).
// - The speed is reported once the bus reset is over (HAL_PCD_PortSpeedCallback).
// - As on MP1 and MP2, UsbManager (core_m7/usb/usb_manager.hh) owns the USB interrupt.

#include "console/pr_dbg.hh"
#include "device_composite/usbd_composite_builder.h"
#include "device_midi/usbd_midi.h"
#include "drivers/stm32xx.h"
#include "drivers/usb_otg.hh"
#include "drivers/usb_pcd.h"
#include "ld.h"
#include "usbd_cdc.h"
#include "usbd_core.h"
#include "usbd_msc.h"
#include "usbd_video.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

#define DMA_NC __attribute__((section(".dma_nc")))

extern "C" char _sdma_nc[]; // linker script

DMA_NC PCD_HandleTypeDef hpcd;

namespace
{
// The transfers to and from our own (cached) memory fit: CDC, MIDI, and MSC packets are at most 512 bytes. (MSC's
// zero-copy READs and WRITEs, of up to MSC_DIRECT_MAX_XFER, are to and from the developer drive, which isn't cached.)
constexpr uint32_t BounceBufferSize = 512;

struct OutTransfer {
	uint8_t *dst = nullptr; // the class's buffer: where the data is copied to when it arrives
};

DMA_NC alignas(32) std::array<std::array<uint8_t, BounceBufferSize>, PCD_NUM_EP> out_buffers;
DMA_NC alignas(32) std::array<std::array<uint8_t, BounceBufferSize>, PCD_NUM_EP> in_buffers;
std::array<OutTransfer, PCD_NUM_EP> out_transfers;

bool is_dma_nc(const void *p) {
	auto addr = reinterpret_cast<uintptr_t>(p);
	return addr >= reinterpret_cast<uintptr_t>(_sdma_nc) && addr < reinterpret_cast<uintptr_t>(_M7_REGION_END);
}

// The ITCM (0x00000000) and DTCM (0x20000000): the controller's DMA can't reach them
bool is_tcm(const void *p) {
	auto addr = reinterpret_cast<uintptr_t>(p);
	return addr < 0x40000000;
}

// Memory we don't cache, so the controller can receive into it directly: .dma_nc, and the A53s' memory (MPU region 1
// in system_init.cc: the developer drive is there)
bool is_uncached(const void *p) {
	auto addr = reinterpret_cast<uintptr_t>(p);
	return is_dma_nc(p) || (addr >= 0x40000000 && addr < 0x80000000);
}

} // namespace

void HAL_PCD_MspInit(PCD_HandleTypeDef *) {
	mdrivlib::UsbOtg1::init(mdrivlib::UsbOtg1::Role::Device);
}

void HAL_PCD_MspDeInit(PCD_HandleTypeDef *) {
	mdrivlib::UsbOtg1::deinit();
}

/*******************************************************************************
					   LL Driver Callbacks (PCD -> USB Device Library)
*******************************************************************************/

void HAL_PCD_SetupStageCallback(PCD_HandleTypeDef *hpcd) {
	USBD_LL_SetupStage((USBD_HandleTypeDef *)hpcd->pData, (uint8_t *)hpcd->Setup);
}

void HAL_PCD_DataOutStageCallback(PCD_HandleTypeDef *hpcd, uint8_t epnum) {
	auto &xfer = out_transfers[epnum];
	if (xfer.dst) {
		std::memcpy(xfer.dst, out_buffers[epnum].data(), HAL_PCD_EP_GetRxCount(hpcd, epnum));
		USBD_LL_DataOutStage((USBD_HandleTypeDef *)hpcd->pData, epnum, xfer.dst);
	} else
		USBD_LL_DataOutStage((USBD_HandleTypeDef *)hpcd->pData, epnum, hpcd->OUT_ep[epnum].xfer_buff);
}

void HAL_PCD_DataInStageCallback(PCD_HandleTypeDef *hpcd, uint8_t epnum) {
	USBD_LL_DataInStage((USBD_HandleTypeDef *)hpcd->pData, epnum, hpcd->IN_ep[epnum].xfer_buff);
}

void HAL_PCD_SOFCallback(PCD_HandleTypeDef *hpcd) {
	USBD_LL_SOF((USBD_HandleTypeDef *)hpcd->pData);
}

void HAL_PCD_ResetCallback(PCD_HandleTypeDef *hpcd) {
	USBD_LL_Reset((USBD_HandleTypeDef *)hpcd->pData);
}

void HAL_PCD_PortSpeedCallback(PCD_HandleTypeDef *hpcd) {
	auto speed = hpcd->Init.speed == PCD_SPEED_HIGH ? USBD_SPEED_HIGH : USBD_SPEED_FULL;
	USBD_LL_SetSpeed((USBD_HandleTypeDef *)hpcd->pData, speed);
}

void HAL_PCD_SuspendCallback(PCD_HandleTypeDef *hpcd) {
	USBD_LL_Suspend((USBD_HandleTypeDef *)hpcd->pData);
}

void HAL_PCD_ResumeCallback(PCD_HandleTypeDef *hpcd) {
	USBD_LL_Resume((USBD_HandleTypeDef *)hpcd->pData);
}

/*******************************************************************************
					   LL Driver Interface (USB Device Library --> PCD)
*******************************************************************************/
static void reset_class_arena();

USBD_StatusTypeDef USBD_LL_Init(USBD_HandleTypeDef *pdev) {
	hpcd.Instance = USB_OTG1;
	hpcd.Init.speed = PCD_SPEED_HIGH;
	// The PCD only reports the speed when it changes from this (HAL_PCD_PortSpeedCallback), so the library must start
	// from the same. (Its speed outlives a restart: left at full speed by the last connection, the classes would open
	// their bulk endpoints for 64-byte packets on a high speed bus.)
	USBD_LL_SetSpeed(pdev, USBD_SPEED_HIGH);
	hpcd.Init.phy_itface = PCD_PHY_UTMI;
	hpcd.Init.ep0_mps = USB_MAX_EP0_SIZE;
	hpcd.Init.Sof_enable = false;

	/* Link The driver to the stack */
	hpcd.pData = pdev;
	pdev->pData = &hpcd;

	// Note: Library was altered here:
	// Force this to null, so ST USB library doesn't try to de-init it
	((USBD_HandleTypeDef *)hpcd.pData)->pClassData = nullptr;

	if (auto err = HAL_PCD_Init(&hpcd); err != HAL_OK) {
		printf("M7: USB: HAL_PCD_Init failed (%d)\n", err);
		return USBD_FAIL;
	}

	out_transfers = {};
	reset_class_arena();

	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_DeInit(USBD_HandleTypeDef *pdev) {
	HAL_PCD_DeInit((PCD_HandleTypeDef *)pdev->pData);
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_Start(USBD_HandleTypeDef *pdev) {
	HAL_PCD_Start((PCD_HandleTypeDef *)pdev->pData);
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_Stop(USBD_HandleTypeDef *pdev) {
	HAL_PCD_Stop((PCD_HandleTypeDef *)pdev->pData);
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_OpenEP(USBD_HandleTypeDef *pdev, uint8_t ep_addr, uint8_t ep_type, uint16_t ep_mps) {
	HAL_PCD_EP_Open((PCD_HandleTypeDef *)pdev->pData, ep_addr, ep_mps, ep_type);
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_CloseEP(USBD_HandleTypeDef *pdev, uint8_t ep_addr) {
	HAL_PCD_EP_Close((PCD_HandleTypeDef *)pdev->pData, ep_addr);
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_FlushEP(USBD_HandleTypeDef *pdev, uint8_t ep_addr) {
	// On the STM32s' controllers, flushing an OUT endpoint only empties the shared RX FIFO: a receive the class has
	// armed stays armed. Here a flush cancels the endpoint's queued transfer, so leave OUT endpoints be. (When the host
	// clears the MSC class's halts, it flushes the OUT endpoint after it has armed it for the next command, which then
	// never arrives.)
	if (!(ep_addr & 0x80))
		return USBD_OK;
	HAL_PCD_EP_Flush((PCD_HandleTypeDef *)pdev->pData, ep_addr);
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_StallEP(USBD_HandleTypeDef *pdev, uint8_t ep_addr) {
	HAL_PCD_EP_SetStall((PCD_HandleTypeDef *)pdev->pData, ep_addr);
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_ClearStallEP(USBD_HandleTypeDef *pdev, uint8_t ep_addr) {
	HAL_PCD_EP_ClrStall((PCD_HandleTypeDef *)pdev->pData, ep_addr);
	return USBD_OK;
}

uint8_t USBD_LL_IsStallEP(USBD_HandleTypeDef *pdev, uint8_t ep_addr) {
	auto *hpcd = (PCD_HandleTypeDef *)pdev->pData;

	if ((ep_addr & 0x80) == 0x80) {
		return hpcd->IN_ep[ep_addr & 0x7F].is_stall;
	} else {
		return hpcd->OUT_ep[ep_addr & 0x7F].is_stall;
	}
}

USBD_StatusTypeDef USBD_LL_SetUSBAddress(USBD_HandleTypeDef *pdev, uint8_t dev_addr) {
	HAL_PCD_SetAddress((PCD_HandleTypeDef *)pdev->pData, dev_addr);
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_Transmit(USBD_HandleTypeDef *pdev, uint8_t ep_addr, uint8_t *pbuf, uint32_t size) {
	auto epnum = ep_addr & 0x7F;

	if (size && is_tcm(pbuf)) {
		if (size > BounceBufferSize) {
			pr_err("USB: EP%u IN transfer of %u bytes from the TCM is bigger than its buffer (%u)\n",
				   epnum,
				   (unsigned)size,
				   (unsigned)BounceBufferSize);
			size = BounceBufferSize;
		}
		std::memcpy(in_buffers[epnum].data(), pbuf, size);
		pbuf = in_buffers[epnum].data();
	}

	if (HAL_PCD_EP_Transmit((PCD_HandleTypeDef *)pdev->pData, ep_addr, pbuf, size) != HAL_OK)
		return USBD_BUSY;
	return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_PrepareReceive(USBD_HandleTypeDef *pdev, uint8_t ep_addr, uint8_t *pbuf, uint32_t size) {
	auto epnum = ep_addr & 0x7F;
	auto &xfer = out_transfers[epnum];
	auto *hpcd = (PCD_HandleTypeDef *)pdev->pData;

	// Endpoint 0 is still armed for the zero-length status packet (see HAL_PCD_EP_Receive): leave it be
	if (epnum == 0 && size == 0 && hpcd->OUT_ep[0].busy)
		return HAL_PCD_EP_Receive(hpcd, ep_addr, pbuf, size) == HAL_OK ? USBD_OK : USBD_BUSY;

	if (size == 0 || is_uncached(pbuf)) {
		xfer.dst = nullptr;
	} else {
		if (size > BounceBufferSize) {
			pr_err("USB: EP%u OUT transfer of %u bytes is bigger than its buffer (%u)\n",
				   epnum,
				   (unsigned)size,
				   (unsigned)BounceBufferSize);
			size = BounceBufferSize;
		}
		xfer.dst = pbuf;
		pbuf = out_buffers[epnum].data();
	}

	if (HAL_PCD_EP_Receive(hpcd, ep_addr, pbuf, size) != HAL_OK)
		return USBD_BUSY;
	return USBD_OK;
}

uint32_t USBD_LL_GetRxDataSize(USBD_HandleTypeDef *pdev, uint8_t ep_addr) {
	return HAL_PCD_EP_GetRxCount((PCD_HandleTypeDef *)pdev->pData, ep_addr);
}

// Each registered class allocates its handle here during SetConfiguration and
// releases it on ClrClassConfig. A composite configuration has several classes
// live at once, so this cannot hand out one shared block the way ST's template
// does -- it bump-allocates from an arena instead, and rewinds once every
// allocation has been released. USBD_LL_Init() resets it outright: a fresh
// USBD_Init means every previously handed-out handle is dead.
// (Same as MP1 and MP2, and as on MP2 in .dma_nc: the handles hold buffers that the controller reads and writes.)
//
// Sized for the largest device mode: MIDI + Console (plus the MSC handle, which
// is the biggest of the four and is what the developer-mode drive will add).
static constexpr uint32_t round4(uint32_t n) {
	return (n + 3u) & ~3u;
}

static constexpr uint32_t ArenaSize = std::max(round4(sizeof(USBD_CDC_HandleTypeDef)) +
												   round4(sizeof(USBD_MIDI_HandleTypeDef)) +
												   round4(sizeof(USBD_MSC_BOT_HandleTypeDef)),
											   round4(sizeof(USBD_VIDEO_HandleTypeDef)));

DMA_NC static uint32_t class_arena[ArenaSize / 4];
static uint32_t arena_used;	  // bytes handed out
static uint32_t arena_allocs; // outstanding allocations

static void reset_class_arena() {
	arena_used = 0;
	arena_allocs = 0;
}

void *USBD_static_malloc(uint32_t size) {
	size = round4(size);

	if (arena_used + size > sizeof(class_arena)) {
		// The caller (a class Init) reports this to the core as USBD_EMEM
		return nullptr;
	}

	void *p = reinterpret_cast<uint8_t *>(class_arena) + arena_used;
	arena_used += size;
	arena_allocs++;
	return p;
}

void USBD_static_free(void *p) {
	if (p != nullptr && arena_allocs > 0) {
		// Classes are torn down as a group (USBD_ClrClassConfig / USBD_DeInit),
		// so rewinding when the last one goes is enough to keep this stable
		// across re-enumeration; individual frees are otherwise no-ops.
		if (--arena_allocs == 0)
			arena_used = 0;
	}
}

void USBD_LL_Delay(uint32_t Delay) {
	HAL_Delay(Delay);
}
