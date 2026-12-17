#pragma once
#include "disk_ops.hh"
#include "pr_dbg.hh"
#include "usbh_conf.h"
#include "usbh_def.h"
#include "usbh_msc.h"
#include <algorithm>

static_assert(USBH_MSC_BLOCK_SIZE == FF_MAX_SS, "USB MSC block size must match the FatFS sector size");

class MSCOps : public DiskOps {
	USBH_HandleTypeDef *usbh; // the handle the drive is on (set_host())
	// With the OTG core in DMA mode, a transfer buffer must be word-aligned.
	// FatFS can pass any buffer (e.g. a plugin's f_read into a char array), so
	// unaligned ones go through this bounce buffer, a few sectors at a time.
	static constexpr uint32_t ScratchSectors = 4;
	alignas(8) uint32_t scratch[ScratchSectors * FF_MAX_SS / 4];
	bool is_mounted_ = false;

public:
	enum class Status { NotInit, NotMounted, Mounted };
	Status _status = Status::NotInit;

	MSCOps(MSCOps &other) = delete;

	MSCOps(USBH_HandleTypeDef &usbh)
		: usbh{&usbh} {
	}

	// On a host with several handles (prox: one per device behind a hub), the one the drive is on
	void set_host(USBH_HandleTypeDef &host) {
		usbh = &host;
	}

	// A drive that was disconnected (ejected) reports STA_NOINIT, so FatFS
	// doesn't keep using the volume it mounted from it. While connected, a
	// busy drive (MSC not idle) only reports STA_NODISK, so FatFS doesn't
	// remount it mid-transfer and invalidate open files.
	DSTATUS status() override {
		if (!is_mounted_)
			return STA_NOINIT | STA_NODISK;
		return msc_isready() ? 0 : STA_NODISK;
	}

	DSTATUS initialize() override {
		auto ready = msc_isready();
		if (ready) {
			if (!is_mounted_)
				USBH_UsrLog("MSC is ready, mounting");
			is_mounted_ = true;
		} else
			USBH_DbgLog("MSC is not ready, cannot initialize");

		DSTATUS status = is_mounted_ ? 0 : STA_NODISK;
		status |= ready ? 0 : STA_NOINIT;

		return status;
	}

	DRESULT read(uint8_t *dst, uint32_t sector_start, uint32_t num_sectors) override {
		DRESULT res = RES_ERROR;
		MSC_LUNTypeDef info;
		USBH_StatusTypeDef status = USBH_OK;
		uint8_t lun = 0; //????

		const bool is_unaligned = ((DWORD)dst & 3);
		const uint32_t total_sectors = num_sectors;

		if (is_unaligned) {
			for (uint32_t done = 0; done < total_sectors && status == USBH_OK;) {
				const uint32_t n = std::min(total_sectors - done, ScratchSectors);
				status = USBH_MSC_Read(usbh, lun, sector_start + done, (uint8_t *)scratch, n);

				if (status == USBH_OK) {
					memcpy(&dst[done * FF_MAX_SS], scratch, n * FF_MAX_SS);
					done += n;
				}
			}
		} else {
			status = USBH_MSC_Read(usbh, lun, sector_start, dst, num_sectors);
		}

		if (status == USBH_OK) {
			res = RES_OK;
		} else {
			if (is_unaligned) {
				pr_err("USB MSC read FAILED on unaligned buffer dst=%p (sector %u, %u sectors) - slow "
					   "bounce path; suspect a non-word-aligned read buffer\n",
					   (void *)dst,
					   sector_start,
					   total_sectors);
			}

			USBH_MSC_GetLUNInfo(usbh, lun, &info);

			switch (info.sense.asc) {
				case SCSI_ASC_LOGICAL_UNIT_NOT_READY:
				case SCSI_ASC_MEDIUM_NOT_PRESENT:
				case SCSI_ASC_NOT_READY_TO_READY_CHANGE:
					USBH_ErrLog("USB Disk is not ready!");
					res = RES_NOTRDY;
					break;

				default:
					res = RES_ERROR;
					break;
			}
		}

		return res;
	}

	DRESULT write(const uint8_t *src, uint32_t sector_start, uint32_t num_sectors) override {
		DRESULT res = RES_ERROR;
		MSC_LUNTypeDef info;
		USBH_StatusTypeDef status = USBH_OK;
		uint8_t lun = 0; //????

		if ((DWORD)src & 3) {
			for (uint32_t done = 0; done < num_sectors && status == USBH_OK;) {
				const uint32_t n = std::min(num_sectors - done, ScratchSectors);
				memcpy(scratch, &src[done * FF_MAX_SS], n * FF_MAX_SS);

				status = USBH_MSC_Write(usbh, lun, sector_start + done, (BYTE *)scratch, n);
				done += n;
			}
		} else {
			status = USBH_MSC_Write(usbh, lun, sector_start, (BYTE *)src, num_sectors);
		}

		if (status == USBH_OK) {
			res = RES_OK;
		} else {
			USBH_MSC_GetLUNInfo(usbh, lun, &info);

			switch (info.sense.asc) {
				case SCSI_ASC_WRITE_PROTECTED:
					USBH_ErrLog("USB Disk is Write protected!");
					res = RES_WRPRT;
					break;

				case SCSI_ASC_LOGICAL_UNIT_NOT_READY:
				case SCSI_ASC_MEDIUM_NOT_PRESENT:
				case SCSI_ASC_NOT_READY_TO_READY_CHANGE:
					USBH_ErrLog("USB Disk is not ready!");
					res = RES_NOTRDY;
					break;

				default:
					res = RES_ERROR;
					break;
			}
		}

		return res;
	}

	DRESULT ioctl(uint8_t cmd, uint8_t *buff) override {
		MSC_LUNTypeDef info;
		uint8_t lun = 0; //????

		switch (cmd) {
			case GET_SECTOR_SIZE: // Get R/W sector size (WORD)
				if (USBH_MSC_GetLUNInfo(usbh, lun, &info) != USBH_OK)
					return RES_ERROR;
				*(DWORD *)buff = info.capacity.block_size;
				break;

			case GET_BLOCK_SIZE: // Get erase block size in unit of sector (DWORD)
				if (USBH_MSC_GetLUNInfo(usbh, lun, &info) != USBH_OK)
					return RES_ERROR;
				*(DWORD *)buff = info.capacity.block_size / 512;
				break;

			case GET_SECTOR_COUNT:
				if (USBH_MSC_GetLUNInfo(usbh, lun, &info) != USBH_OK)
					return RES_ERROR;
				*(DWORD *)buff = info.capacity.block_nbr;
				break;

			case MMC_GET_SDSTAT: {
				uint8_t mounted = msc_isready();
				if (mounted)
					is_mounted_ = true;
				*(uint8_t *)buff = mounted;
			} break;

			case CTRL_SYNC:
				break;
			case CTRL_TRIM:
				break;
			case CTRL_EJECT:
				is_mounted_ = false;
				break;

			default:
				return RES_PARERR;
		}
		return RES_OK;
	}

private:
	bool msc_isready() {
		// (Another class can be active on the handle: its pData isn't an MSC handle)
		if (usbh->pActiveClass && usbh->pActiveClass->ClassCode == USB_MSC_CLASS)
			return USBH_MSC_IsReady(usbh);
		else
			return false;
	}
};
