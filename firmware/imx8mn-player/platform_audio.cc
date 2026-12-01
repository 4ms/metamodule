// Audio hardware for the player and the audio test: SAI5 TDM + SDMA, and a PCM3168 codec board on J1003 of the
// 8MNANOLPD4-EVK:
//   pin 21 MCLK (ECSPI2_MISO pad), 36 BCLK (SAI5_RXD2 pad), 37 LRCLK (SAI5_RXD1 pad),
//   35 DAC data to the codec (SAI5_RXD3 pad), 38 ADC data from the codec (SAI5_RXD0 pad),
//   3 SDA / 5 SCL (I2C3, level-shifted to 3.3V on the EVK), 39 GND,
//   40 codec reset, active low (SAI5_RXC pad as GPIO3_IO20).
#include "platform_audio.hh"
#include "drivers/codec_PCM3168_registers.hh"
#include "drivers/sai_tdm.hh"
#include "fsl_i2c.h"
#include "fsl_iomuxc.h"
#include <array>
#include <cstdio>
#include <utility>

extern "C" void mdelay(unsigned int ms);

namespace Audio = Platform::Audio;

namespace
{

///////////// SAI5 on J1003

void sai5_pins() {
	IOMUXC_SetPinMux(IOMUXC_ECSPI2_MISO_SAI5_MCLK, 0);
	IOMUXC_SetPinConfig(IOMUXC_ECSPI2_MISO_SAI5_MCLK, 0xd6);
	IOMUXC_SetPinMux(IOMUXC_SAI5_RXD2_SAI5_TX_BCLK, 0);
	IOMUXC_SetPinConfig(IOMUXC_SAI5_RXD2_SAI5_TX_BCLK, 0xd6);
	IOMUXC_SetPinMux(IOMUXC_SAI5_RXD1_SAI5_TX_SYNC, 0);
	IOMUXC_SetPinConfig(IOMUXC_SAI5_RXD1_SAI5_TX_SYNC, 0xd6);
	IOMUXC_SetPinMux(IOMUXC_SAI5_RXD3_SAI5_TX_DATA0, 0);
	IOMUXC_SetPinConfig(IOMUXC_SAI5_RXD3_SAI5_TX_DATA0, 0xd6);
	IOMUXC_SetPinMux(IOMUXC_SAI5_RXD0_SAI5_RX_DATA0, 0);
	IOMUXC_SetPinConfig(IOMUXC_SAI5_RXD0_SAI5_RX_DATA0, 0xd6);
}

constexpr mdrivlib::SaiTdmConf AudioConf{
	.SaiNum = 5,
	.SdmaNum = 2,
	.tx_dma_event = 9,
	.rx_dma_event = 8,
	.num_outs = 8,
	.num_ins = 6,
	.block_frames = 32,
	.init_pins = sai5_pins,
};

static_assert(AudioConf.num_ins == Audio::NumIns && AudioConf.num_outs == Audio::NumOuts);
static_assert(AudioConf.block_frames == Audio::BlockFrames);

mdrivlib::SaiTdm<AudioConf> sai;
static_assert(decltype(sai)::sample_rate() == Audio::SampleRate);

Audio::Callback user_callback = nullptr;
int codec_addr = -1;

///////////// Codec reset: J1003 pin 40 (SAI5_RXC pad as GPIO3_IO20), active low

constexpr uint32_t CodecResetPin = 20;

void codec_reset_init() {
	GPIO3->DR &= ~(1u << CodecResetPin); // in reset
	GPIO3->GDIR |= (1u << CodecResetPin);
	IOMUXC_SetPinMux(IOMUXC_SAI5_RXC_GPIO3_IO20, 0);
	IOMUXC_SetPinConfig(IOMUXC_SAI5_RXC_GPIO3_IO20, 0xd6);
}

void codec_reset_release() {
	GPIO3->DR |= (1u << CodecResetPin);
}

///////////// I2C3 and the PCM3168

constexpr uint32_t I2cClockHz = 24'000'000;

void i2c3_init() {
	CLOCK_SetRootMux(kCLOCK_RootI2c3, kCLOCK_I2cRootmuxOsc24M);
	CLOCK_SetRootDivider(kCLOCK_RootI2c3, 1, 1);
	IOMUXC_SetPinMux(IOMUXC_I2C3_SCL_I2C3_SCL, 1U);
	IOMUXC_SetPinConfig(IOMUXC_I2C3_SCL_I2C3_SCL, 0x1C3);
	IOMUXC_SetPinMux(IOMUXC_I2C3_SDA_I2C3_SDA, 1U);
	IOMUXC_SetPinConfig(IOMUXC_I2C3_SDA_I2C3_SDA, 0x1C3);

	i2c_master_config_t cfg;
	I2C_MasterGetDefaultConfig(&cfg);
	cfg.baudRate_Bps = 100'000;
	I2C_MasterInit(I2C3, &cfg, I2cClockHz);
}

status_t i2c_xfer(uint8_t addr, i2c_direction_t dir, uint8_t reg, uint8_t *data, size_t len) {
	i2c_master_transfer_t xfer{};
	xfer.flags = kI2C_TransferDefaultFlag;
	xfer.slaveAddress = addr;
	xfer.direction = dir;
	xfer.subaddress = reg;
	xfer.subaddressSize = 1;
	xfer.data = data;
	xfer.dataSize = len;
	return I2C_MasterTransferBlocking(I2C3, &xfer);
}

bool i2c_present(uint8_t addr) {
	uint8_t dummy;
	i2c_master_transfer_t xfer{};
	xfer.flags = kI2C_TransferDefaultFlag;
	xfer.slaveAddress = addr;
	xfer.direction = kI2C_Read;
	xfer.data = &dummy;
	xfer.dataSize = 1;
	return I2C_MasterTransferBlocking(I2C3, &xfer) == kStatus_Success;
}

void i2c_scan_bus() {
	printf("I2C3 devices:");
	bool any = false;
	for (uint8_t a = 0x08; a < 0x78; a++) {
		if (i2c_present(a)) {
			printf(" 0x%02x", a);
			any = true;
		}
	}
	printf(any ? "\n" : " none\n");
}

bool codec_write(uint8_t addr, uint8_t reg, uint8_t val) {
	return i2c_xfer(addr, kI2C_Write, reg, &val, 1) == kStatus_Success;
}

int codec_read(uint8_t addr, uint8_t reg) {
	uint8_t val = 0;
	return i2c_xfer(addr, kI2C_Read, reg, &val, 1) == kStatus_Success ? val : -1;
}

// Same setup as MetaModule MP1 (mdrivlib drivers/codec_PCM3168.cc): slave, 24-bit I2S TDM, 48kHz single rate,
// differential ADC inputs, ADC high-pass filters off.
bool codec_init(uint8_t addr) {
	using namespace mdrivlib::CodecPCM3168Register;
	// ORs register fields (of different enum types) into a byte
	auto v = [](auto... fields) { return uint8_t((uint32_t(std::to_underlying(fields)) | ...)); };
	const std::array<std::pair<uint8_t, uint8_t>, 11> regs{{
		{ResetControl::Address, v(ResetControl::NoReset, ResetControl::NoResync, ResetControl::Single)},
		{DacControl1::Address, v(DacControl1::I2S_TDM_24bit, DacControl1::SlaveMode)},
		{DacControl2::Address, DacControl2::DacAllEnable},
		{DacSoftMute::Address, v(DacSoftMute::NoDacMuted)},
		{DacAllAtten::Address, v(DacAtten::ZeroDB)},
		{AdcSamplingMode::Address, v(AdcSamplingMode::Single)},
		{AdcControl1::Address, v(AdcControl1::SlaveMode, AdcControl1::I2S_TDM_24bit)},
		{AdcControl2::Address, v(AdcControl2::AdcAllHPFDisabled)},
		{AdcSoftMute::Address, v(AdcSoftMute::NoAdcMuted)},
		{AdcAllAtten::Address, v(AdcAtten::ZeroDB)},
		{AdcInputType::Address, v(AdcInputType::AllAdcDifferential)},
	}};

	// Mode control register reset and resync, now that the clocks run
	codec_write(addr, ResetControl::Address, v(ResetControl::Reset, ResetControl::Resync, ResetControl::Single));
	mdelay(10);

	bool ok = true;
	for (auto [reg, val] : regs) {
		if (!codec_write(addr, reg, val)) {
			printf("Codec: writing 0x%02x failed\n", reg);
			ok = false;
		}
	}
	printf("Codec registers 0x40-0x42: %02x %02x %02x, 0x50-0x51: %02x %02x\n",
		   codec_read(addr, 0x40),
		   codec_read(addr, 0x41),
		   codec_read(addr, 0x42),
		   codec_read(addr, 0x50),
		   codec_read(addr, 0x51));
	return ok;
}

} // namespace

namespace Platform::Audio
{

int init(Callback callback) {
	user_callback = callback;

	codec_reset_init();
	i2c3_init();

	sai.init([](uint32_t block) {
		if (user_callback)
			user_callback(sai.in_block(block), sai.out_block(block));
	});

	// The codec comes out of reset with its system clock (MCLK) running
	sai.start_mclk();
	mdelay(10);
	codec_reset_release();
	mdelay(20);

	codec_addr = -1;
	for (uint8_t a = 0x44; a <= 0x47; a++) {
		if (i2c_present(a)) {
			codec_addr = a;
			break;
		}
	}
	return codec_addr;
}

void start() {
	sai.start();
	if (codec_addr >= 0) {
		mdelay(10);
		codec_init(codec_addr);
	}
}

Stats stats() {
	return {sai.stats.blocks, sai.stats.late, sai.stats.sai_errors};
}

uint32_t tx_bit_count() {
	return I2S5->TBCR;
}

uint32_t rx_bit_count() {
	return I2S5->RBCR;
}

void i2c_scan() {
	i2c_scan_bus();
}

} // namespace Platform::Audio
