#pragma once
#include "fs/norflash_layout.hh"
#include <cstdint>
#include <cstring>

// prox version of mdrivlib's drivers/qspi_flash_driver.hh (MP1's QUADSPI NOR flash driver).
// STUB: prox has no NOR flash driver yet (the i.MX8MN's would be on FlexSPI, see conf/qspi_flash_conf.hh). This is
// the patch volume's part of the flash in RAM (allocated on first use), so PatchStorage's NorFlash volume works (the
// default patches, the settings file) until the next reset. Everything else in the flash reads as erased, and can't
// be written.
namespace mdrivlib
{

struct QSpiFlash {
	enum ErrorCode { None, Busy, Timeout, Unknown };
	enum UseInterruptFlags { EXECUTE_BACKGROUND, EXECUTE_FOREGROUND };

	static constexpr uint32_t SECTOR = 4096;
	static constexpr uint32_t BLOCK_32K = 32 * 1024;
	static constexpr uint32_t BLOCK_64K = 64 * 1024;

	static constexpr uint32_t RamStart = PatchVolFlashOffset;
	static constexpr uint32_t RamSize = PatchVolFlashSize + CalDataFlashSize;

	QSpiFlash() = default;
	template<typename T>
	QSpiFlash(T const &) {
	}

	bool check_chip_id(uint32_t, uint32_t) {
		return true;
	}

	bool read(uint8_t *data, uint32_t addr, uint32_t size, UseInterruptFlags = EXECUTE_FOREGROUND) {
		for (uint32_t i = 0; i < size; i++) {
			auto *b = byte(addr + i);
			data[i] = b ? *b : 0xFF;
		}
		return true;
	}

	bool write(const uint8_t *data, uint32_t addr, uint32_t size) {
		if (!in_ram(addr, size))
			return false;
		// NOR: programming only clears bits
		for (uint32_t i = 0; i < size; i++)
			*byte(addr + i) &= data[i];
		return true;
	}

	bool write_page(const uint8_t *data, uint32_t addr, uint32_t size, UseInterruptFlags = EXECUTE_FOREGROUND) {
		return write(data, addr, size);
	}

	bool erase(uint32_t size, uint32_t addr) {
		if (!in_ram(addr, size))
			return false;
		std::memset(byte(addr), 0xFF, size);
		return true;
	}

	bool is_ready() {
		return true;
	}

	uint32_t get_chip_size_bytes() const {
		return 16 * 1024 * 1024;
	}

private:
	uint8_t *ram = nullptr;

	static bool in_ram(uint32_t addr, uint32_t size) {
		return addr >= RamStart && addr + size <= RamStart + RamSize;
	}

	uint8_t *byte(uint32_t addr) {
		if (!in_ram(addr, 1))
			return nullptr;
		if (!ram) {
			ram = new uint8_t[RamSize];
			std::memset(ram, 0xFF, RamSize);
		}
		return &ram[addr - RamStart];
	}
};

} // namespace mdrivlib
