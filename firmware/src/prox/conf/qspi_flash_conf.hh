#pragma once
#include "drivers/flexspi_nor.hh"
#include <cstdint>

constexpr mdrivlib::FlexSpiNorConfig qspi_patchflash_conf{
	.size_bytes = 32 * 1024 * 1024, .root_post_div = 6, .read_dummy_cycles = 8};

constexpr uint32_t qspi_patchflash_chip_id = 0x19BB20;
constexpr uint32_t qspi_patchflash_chip_id_mask = 0xFFFFFF;
