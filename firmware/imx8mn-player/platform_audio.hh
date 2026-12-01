#pragma once
// Audio on the 8MNANOLPD4-EVK with a PCM3168 codec board on J1003 (see README): SAI5 TDM + SDMA
// (mdrivlib target/imx8mn_ca53/drivers/sai_tdm.hh). Built on the platform side (platform_audio.cc); this
// header has no mdrivlib includes, so the engine side (player.cc) can use it.
#include <cstdint>

namespace Platform::Audio
{

constexpr uint32_t NumIns = 6;
constexpr uint32_t NumOuts = 8;
constexpr uint32_t BlockFrames = 32;
constexpr uint32_t SampleRate = 48000;

// Called in the SDMA interrupt, on core 0, every BlockFrames frames: process in (BlockFrames frames of NumIns
// samples) into out (BlockFrames frames of NumOuts). Each sample is a 32-bit word with the 24-bit codec sample in
// bits 31:8.
using Callback = void (*)(const int32_t *in, int32_t *out);

// Sets up SAI5 and SDMA, starts MCLK, takes the codec out of reset, and sets it up if it answers on I2C3.
// Returns the codec's I2C address, or -1 if none answered.
int init(Callback callback);

// Starts audio: the callback runs from the next block on
void start();

struct Stats {
	uint32_t blocks;	 // callbacks
	uint32_t late;		 // interrupts that found both input blocks done (the callback overran a block)
	uint32_t sai_errors; // SAI FIFO underruns/overruns
};
Stats stats();

// SAI5 bit counters (TX, RX): bit clocks since start
uint32_t tx_bit_count();
uint32_t rx_bit_count();

// Prints the addresses that answer on I2C3
void i2c_scan();

} // namespace Platform::Audio
