// Audio test: SAI5 TDM + SDMA (mdrivlib target/imx8mn_ca53/drivers/sai_tdm.hh) with a PCM3168 codec board on the
// 8MNANOLPD4-EVK's 40-pin header J1003:
//   pin 21 MCLK (ECSPI2_MISO pad), 36 BCLK (SAI5_RXD2 pad), 37 LRCLK (SAI5_RXD1 pad),
//   35 DAC data to the codec (SAI5_RXD3 pad), 38 ADC data from the codec (SAI5_RXD0 pad),
//   3 SDA / 5 SCL (I2C3, level-shifted to 3.3V on the EVK), 39 GND,
//   40 codec reset, active low (SAI5_RXC pad as GPIO3_IO20).
//
// Scans I2C3, sets up the PCM3168 if it answers (at 0x44-0x47), then runs audio: outputs 1-6 = inputs 1-6,
// output 7 = 440 Hz sine, output 8 = 1 kHz sine (both -6 dBFS). With no codec, runs a loopback test instead
// (jumper pin 35 to pin 38): checks that each slot comes back on its own channel, in order. Prints, every second: blocks per second,
// late callbacks, DMA restarts, SAI FIFO errors, the callback's time, and each input's peak level.
// Prints "Done." after RUN_SECONDS, and keeps running.

#include "drivers/codec_PCM3168_registers.hh"
#include "drivers/cycle_counter.hh"
#include "drivers/sai_tdm.hh"
#include "fsl_i2c.h"
#include "fsl_iomuxc.h"
#include "platform.hh"
#include <array>
#include <cmath>
#include <cstdio>
#include <utility>

#ifndef RUN_SECONDS
#define RUN_SECONDS 10
#endif

extern "C" void mdelay(unsigned int ms);

namespace
{

constexpr uint32_t CpuMHz = 1500;
constexpr uint32_t VddArm_mV = 1000;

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

using Audio = mdrivlib::SaiTdm<AudioConf>;
Audio audio;

constexpr uint32_t NumIns = AudioConf.num_ins;
constexpr uint32_t NumOuts = AudioConf.num_outs;
constexpr uint32_t BlockFrames = AudioConf.block_frames;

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

void i2c_scan() {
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

///////////// The audio callback

struct Meters {
	std::array<int32_t, NumIns> peak{};
	uint32_t max_cycles = 0;
};
Meters meters;

float phase7 = 0, phase8 = 0;
mdrivlib::CycleCounter *cycles;

// Loopback mode (no codec; TX data jumpered to RX data): each output slot gets a word with the frame number in
// bits 31:8 and the channel in bits 7:4 (0xA in 3:0). Each input slot must come back with its own channel, and
// the frame numbers must count up by one.
bool loopback_mode = false;
struct Loopback {
	uint32_t good = 0;		// frames with every channel right, following the last frame
	uint32_t bad = 0;		// frames with a wrong channel or frame number
	uint32_t silent = 0;	// frames of all zeros
	uint32_t latency = 0;	// frames from output to input
};
Loopback loop;
uint32_t out_frame = 0;
uint32_t last_in_frame = 0;
bool last_was_silent = true;

void process_loopback(const int32_t *in, int32_t *out) {
	for (uint32_t f = 0; f < BlockFrames; f++) {
		uint32_t in_frame = uint32_t(in[f * NumIns]) >> 8;
		bool zero = true, ok = true;
		for (uint32_t ch = 0; ch < NumIns; ch++) {
			auto w = uint32_t(in[f * NumIns + ch]);
			zero = zero && (w == 0);
			ok = ok && ((w & 0xFF) == ((ch << 4) | 0xA)) && ((w >> 8) == in_frame);
		}
		// (The first frame after silence has no previous frame number to follow)
		bool in_sequence = last_was_silent || in_frame == ((last_in_frame + 1) & 0xFFFFFF);
		if (zero)
			loop.silent++;
		else if (ok && in_sequence)
			loop.good++;
		else
			loop.bad++;
		last_in_frame = in_frame;
		last_was_silent = zero;
		loop.latency = (out_frame - in_frame) & 0xFFFFFF;

		for (uint32_t ch = 0; ch < NumOuts; ch++)
			out[f * NumOuts + ch] = int32_t((out_frame << 8) | (ch << 4) | 0xA);
		out_frame = (out_frame + 1) & 0xFFFFFF;
	}
}

void process_audio(const int32_t *in, int32_t *out);

void process(uint32_t block) {
	cycles->start_measurement();

	const int32_t *in = audio.in_block(block);
	int32_t *out = audio.out_block(block);

	if (loopback_mode)
		process_loopback(in, out);
	else
		process_audio(in, out);

	cycles->end_measurement();
	auto t = cycles->get_last_measurement_raw();
	if (t > meters.max_cycles)
		meters.max_cycles = t;
}

// Outputs 1-6 = inputs 1-6, outputs 7-8 = sines. Meters the inputs.
void process_audio(const int32_t *in, int32_t *out) {
	constexpr float Fs = Audio::sample_rate();
	constexpr float TwoPi = 6.2831853f;
	constexpr float Amp = 0.5f * 2147483647.f; // -6 dBFS
	for (uint32_t f = 0; f < BlockFrames; f++) {
		for (uint32_t ch = 0; ch < NumIns; ch++) {
			auto s = in[f * NumIns + ch];
			out[f * NumOuts + ch] = s;
			auto mag = s < 0 ? (s == INT32_MIN ? INT32_MAX : -s) : s;
			if (mag > meters.peak[ch])
				meters.peak[ch] = mag;
		}
		out[f * NumOuts + 6] = int32_t(Amp * sinf(phase7));
		out[f * NumOuts + 7] = int32_t(Amp * sinf(phase8));
		phase7 += TwoPi * 440.f / Fs;
		phase8 += TwoPi * 1000.f / Fs;
		if (phase7 > TwoPi)
			phase7 -= TwoPi;
		if (phase8 > TwoPi)
			phase8 -= TwoPi;
	}
}

float dBFS(int32_t peak) {
	return peak <= 0 ? -144.f : 20.f * log10f(float(peak) / 2147483648.f);
}

} // namespace

int main() {
	setvbuf(stdout, nullptr, _IONBF, 0);

	auto mhz = Platform::set_cpu_clock(CpuMHz, VddArm_mV);
	printf("A53 clock: %u MHz. Audio test: SAI5 TDM, %u outs / %u ins, %u kHz, %u-frame blocks\n",
		   unsigned(mhz),
		   unsigned(NumOuts),
		   unsigned(NumIns),
		   unsigned(Audio::sample_rate() / 1000),
		   unsigned(BlockFrames));

	static mdrivlib::CycleCounter counter;
	cycles = &counter;

	codec_reset_init();
	i2c3_init();

	// The codec comes out of reset with its system clock (MCLK) running
	audio.init(process);
	audio.start_mclk();
	mdelay(10);
	codec_reset_release();
	mdelay(20);
	i2c_scan();

	int codec_addr = -1;
	for (uint8_t a = 0x44; a <= 0x47; a++) {
		if (i2c_present(a)) {
			codec_addr = a;
			break;
		}
	}
	if (codec_addr < 0) {
		printf("No PCM3168 at 0x44-0x47: loopback test (jumper J1003 pin 35 to pin 38)\n");
		loopback_mode = true;
	}

	audio.start();

	if (codec_addr >= 0) {
		printf("PCM3168 at 0x%02x\n", codec_addr);
		mdelay(10);
		codec_init(codec_addr);
	}

	auto ticks_per_sec = Platform::ticks_per_sec();
	auto next = Platform::ticks() + ticks_per_sec;
	uint32_t last_blocks = 0;
	uint32_t last_tbcr = I2S5->TBCR, last_rbcr = I2S5->RBCR;
	for (uint32_t sec = 1;; sec++) {
		while (Platform::ticks() < next)
			asm volatile("wfi");
		next += ticks_per_sec;

		uint32_t blocks = audio.stats.blocks;
		uint32_t tbcr = I2S5->TBCR, rbcr = I2S5->RBCR;
		if (sec == 1)
			printf("Bit clocks: TX %u Hz, RX %u Hz\n", unsigned(tbcr - last_tbcr), unsigned(rbcr - last_rbcr));
		last_tbcr = tbcr;
		last_rbcr = rbcr;
		auto m = meters;
		meters = {};

		if (sec <= RUN_SECONDS || sec % 10 == 0) {
			printf("%3us: %u blocks/s, late %u, DMA restarts %u, SAI errors %u, callback %.1f us max. In (dBFS):",
				   unsigned(sec),
				   unsigned(blocks - last_blocks),
				   unsigned(audio.stats.late),
				   unsigned(audio.stats.restarts),
				   unsigned(audio.stats.sai_errors),
				   float(m.max_cycles) / float(mhz));
			for (auto p : m.peak)
				printf(" %.0f", dBFS(p));
			printf("\n");
			if (loopback_mode) {
				printf("     Loopback: %u frames good, %u bad, %u silent. Latency %u frames\n",
					   unsigned(loop.good),
					   unsigned(loop.bad),
					   unsigned(loop.silent),
					   unsigned(loop.latency));
			}
		}
		last_blocks = blocks;

		if (sec == RUN_SECONDS)
			printf("Done. (Audio keeps running; stats every 10s)\n");
	}
}
