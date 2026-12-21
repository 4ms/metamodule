#pragma once
#include "conf/sdcard_conf.hh"
#include "disk_ops.hh"
#include "drivers/sdcard.hh"

namespace MetaModule
{

template<mdrivlib::SDCardConfC ConfT>
class SDCardOps : public DiskOps {
	mdrivlib::SDCard<ConfT> sd;
	constexpr static uint32_t SDBlockSize = 512;

public:
	// enum class Status { NotInit, InUse, NotInUse, Mounted, Unmounted };
	enum class Status { NotInit, NoCard, Mounted };

	SDCardOps(SDCardOps &other) = delete;

	SDCardOps() = default;

	void poll_async() {
		sd.poll();
	}

	// While it exists, write() may return before the data has been read from the caller's buffer.
	// The caller must not change the buffer until buffer_in_use() returns false.
	struct AsyncWriteScope {
		SDCardOps &ops;
		explicit AsyncWriteScope(SDCardOps &ops)
			: ops{ops} {
			ops.async_write_allowed = true;
		}
		~AsyncWriteScope() {
			ops.async_write_allowed = false;
		}
	};

	bool buffer_in_use() {
		sd.poll();
		return sd.buffer_in_use();
	}

	bool busy() {
		return sd.poll() != mdrivlib::SDCard<ConfT>::AsyncState::Idle;
	}

	// The data of the last async write did not reach the card
	bool take_transfer_error() {
		return sd.take_transfer_error();
	}

	// A card that was removed reports STA_NOINIT too. Otherwise FatFS keeps
	// using the volume it mounted from that card, and the root dir of the
	// removed card still opens (it needs no disk read).
	DSTATUS status() override {
		return (_status == Status::Mounted) ? 0 : (STA_NOINIT | STA_NODISK);
	}

	// FatFS calls this :
	// - in f_mkfs(),
	// - and when it mouts the disk in f_mount(_,_,1)
	// - and the first time FatFS attempts a read/write/stat if the disk is not yet mounted
	DSTATUS initialize() override {
		if (_status == Status::NotInit)
			sd.init();

		if (sd.detect_card()) {
			_status = Status::Mounted;
			return 0;
		} else {
			_status = Status::NoCard;
			return STA_NOINIT | STA_NODISK;
		}
	}

	DRESULT read(uint8_t *dst, uint32_t sector_start, uint32_t num_sectors) override {
		if (!sd.detect_card()) {
			_status = Status::NoCard;
			return RES_NOTRDY;
		}

		const uint32_t size_bytes = num_sectors * sd.BlockSize;
		auto ok = sd.read({dst, size_bytes}, sector_start);
		return ok ? RES_OK : RES_ERROR;
	}

	DRESULT write(const uint8_t *src, uint32_t sector_start, uint32_t num_sectors) override {
		if (!sd.detect_card()) {
			_status = Status::NoCard;
			return RES_NOTRDY;
		}

		// A programming error of the previous async write is reported on this write
		sd.wait_idle();
		if (sd.take_async_error())
			return RES_ERROR;

		const uint32_t size_bytes = num_sectors * sd.BlockSize;
		const bool aligned = ((uint32_t)src & 0b11) == 0;

		// FatFS writes its own buffers (FAT, directories, file buffer) one sector at a time, so multi-sector
		// writes come from the caller's buffer. Except in dir_clear() and f_mkfs(), which write several sectors
		// from buffers that may be gone right after the call: f_mkfs() and calls that add a directory entry
		// (f_mkdir(), f_rename(), f_open() that creates a file, f_setlabel()) must never run with
		// async_write_allowed.
		if (async_write_allowed && num_sectors > 1 && aligned) {
			auto ok = sd.start_write_dma({src, size_bytes}, sector_start);
			return ok ? RES_OK : RES_ERROR;
		}

		auto ok = sd.write({src, size_bytes}, sector_start);
		return ok ? RES_OK : RES_ERROR;
	}

	DRESULT ioctl(uint8_t cmd, uint8_t *buff) override {
		if (_status == Status::NotInit)
			return RES_NOTRDY;

		switch (cmd) {
			case GET_SECTOR_SIZE: // Get R/W sector size (WORD)
				*(WORD *)buff = sd.BlockSize;
				break;

			case GET_BLOCK_SIZE: // Get erase block size in unit of sector (DWORD)
				*(DWORD *)buff = 1;
				break;

			case GET_SECTOR_COUNT: {
				uint32_t num_blocks = sd.get_card_num_blocks();
				if (!num_blocks)
					return RES_NOTRDY;
				*(DWORD *)buff = num_blocks;
			} break;

			case MMC_GET_SDSTAT: {
				uint8_t mounted = sd.detect_card();
				*(uint8_t *)buff = mounted;
				if (_status != Status::NotInit)
					_status = mounted ? Status::Mounted : Status::NoCard;
			} break;

			case CTRL_EJECT: {
				if (_status != Status::NotInit)
					_status = Status::NoCard;
				return RES_OK;
			} break;

			case CTRL_SYNC: {
				sd.wait_idle();
				return sd.take_async_error() ? RES_ERROR : RES_OK;
			} break;

			default:
				return RES_PARERR;
		}

		return RES_OK;
	}

private:
	Status _status = Status::NotInit;
	bool async_write_allowed = false;
};

} // namespace MetaModule
