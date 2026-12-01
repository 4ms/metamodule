#pragma once
#include "drivers/pin.hh"
#include "drivers/sai_config_struct.hh"
#include "fsl_iomuxc.h"

namespace MetaModule
{

// The PCM3168 (on the EVK: a PCM3168 module on J1003, see README.md): SAI5 TDM, SDMA2.
// The codec driver looks for it at CodecBusAddress's address first, then the other three.
constexpr uint8_t CodecBusAddress = 0b00; // p1: ADR0 = ADR1 = GND -> 0x44

inline void codec_sai_init_pins() {
	using namespace mdrivlib;
	constexpr uint32_t pad = PadCtl::DSE(6) | PadCtl::FSEL(2) | PadCtl::HYS; // 0xd6
	init_pad({IOMUXC_ECSPI2_MISO_SAI5_MCLK}, pad);
	init_pad({IOMUXC_SAI5_RXD2_SAI5_TX_BCLK}, pad);
	init_pad({IOMUXC_SAI5_RXD1_SAI5_TX_SYNC}, pad);
	init_pad({IOMUXC_SAI5_RXD3_SAI5_TX_DATA0}, pad);
	init_pad({IOMUXC_SAI5_RXD0_SAI5_RX_DATA0}, pad);
}

const mdrivlib::SaiConfig codec_sai_conf = {
	.sai_num = 5,
	.sdma_num = 2,
	.tx_dma_event = 9,
	.rx_dma_event = 8,
	.tx_dma_channel = 1,
	.rx_dma_channel = 2,
	.dma_priority = 6,
	.irq_priority1 = 0,
	.tx_data_line = 0,
	.rx_data_line = 0,
	.samplerate = 48000,
	.num_tdm_ins = 6,
	.num_tdm_outs = 8,
	.frames_per_dma_req = 2,
	.init_pins = codec_sai_init_pins,
	.reset_pin = {mdrivlib::GPIO::_3, mdrivlib::PinNum::_20, {IOMUXC_SAI5_RXC_GPIO3_IO20}},
	.bus_address = CodecBusAddress,
};

} // namespace MetaModule
