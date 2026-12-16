#pragma once
#include "conf/p1_pins.hh"
#include "drivers/pin.hh"
#include "drivers/sai_config_struct.hh"
#include "fsl_iomuxc.h"

namespace MetaModule
{

constexpr uint8_t CodecBusAddress = 0b00; // p1: ADR0 = ADR1 = GND -> 0x44. The codec driver tries the other three too.

#ifdef PROX_EVK
// The PCM3168 module on the EVK's J1003 (see README.md): SAI5 TDM, SDMA2
inline void codec_sai_init_pins() {
	using namespace mdrivlib;
	constexpr uint32_t pad = PadCtl::DSE(6) | PadCtl::FSEL(2) | PadCtl::HYS; // 0xd6
	init_pad({IOMUXC_ECSPI2_MISO_SAI5_MCLK}, pad);
	init_pad({IOMUXC_SAI5_RXD2_SAI5_TX_BCLK}, pad);
	init_pad({IOMUXC_SAI5_RXD1_SAI5_TX_SYNC}, pad);
	init_pad({IOMUXC_SAI5_RXD3_SAI5_TX_DATA0}, pad);
	init_pad({IOMUXC_SAI5_RXD0_SAI5_RX_DATA0}, pad);
}

constexpr uint32_t CodecSaiNum = 5;
constexpr uint32_t CodecTxDmaEvent = 9; // SDMA2 (Linux's imx8mn.dtsi: sai5 dmas)
constexpr uint32_t CodecRxDmaEvent = 8;
constexpr mdrivlib::PinDef CodecResetPin{mdrivlib::GPIO::_3, mdrivlib::PinNum::_20, {IOMUXC_SAI5_RXC_GPIO3_IO20}};

#else
// p1 (through the SOM adapter, firmware/imx8mn-bringup/ref/imx8mn-adaptor): the jack board's PCM3168 on SAI3 (all
// 3.3V pads): SAI_MCLK, SAI_SCLK, SAI_LRCLK, SAI_DAC, SAI_ADC on SAI3_MCLK, TXC, TXFS, TXD, RXD. The receiver is
// synchronous to the transmitter, so SAI3_RXC and SAI3_RXFS are free (p1's gate inputs).
inline void codec_sai_init_pins() {
	using namespace mdrivlib;
	constexpr uint32_t pad = PadCtl::DSE(6) | PadCtl::FSEL(2) | PadCtl::HYS; // 0xd6
	init_pad({IOMUXC_SAI3_MCLK_SAI3_MCLK}, pad);
	init_pad({IOMUXC_SAI3_TXC_SAI3_TX_BCLK}, pad);
	init_pad({IOMUXC_SAI3_TXFS_SAI3_TX_SYNC}, pad);
	init_pad({IOMUXC_SAI3_TXD_SAI3_TX_DATA0}, pad);
	init_pad({IOMUXC_SAI3_RXD_SAI3_RX_DATA0}, pad);
}

constexpr uint32_t CodecSaiNum = 3;
constexpr uint32_t CodecTxDmaEvent = 5; // SDMA2 (Linux's imx8mn.dtsi: sai3 dmas)
constexpr uint32_t CodecRxDmaEvent = 4;
constexpr mdrivlib::PinDef CodecResetPin = P1Pins::CodecReset;
#endif

const mdrivlib::SaiConfig codec_sai_conf = {
	.sai_num = CodecSaiNum,
	.sdma_num = 2,
	.tx_dma_event = CodecTxDmaEvent,
	.rx_dma_event = CodecRxDmaEvent,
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
	.reset_pin = CodecResetPin,
	.bus_address = CodecBusAddress,
};

} // namespace MetaModule
