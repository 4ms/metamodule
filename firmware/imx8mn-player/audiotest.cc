// Audio test: SAI5 TDM + SDMA with a PCM3168 codec board on the 8MNANOLPD4-EVK's 40-pin header J1003
// (platform_audio.cc has the wiring).
//
// Scans I2C3, sets up the PCM3168 if it answers (at 0x44-0x47), then runs audio: outputs 1-6 = inputs 1-6,
// output 7 = 440 Hz sine, output 8 = 1 kHz sine (both -6 dBFS). With no codec, runs a loopback test instead
// (jumper pin 35 to pin 38): checks that each slot comes back on its own channel, in order. Prints, every second: blocks per second,
// late callbacks, SAI FIFO errors, the callback's time, and each input's peak level.
// Seconds 4-7 test overruns: the callback is made to take longer (see stress() in main()), and the stats
// show whether the stream recovers. Prints "Done." after RUN_SECONDS, and keeps running.

#include "drivers/cycle_counter.hh"
#include "platform.hh"
#include "platform_audio.hh"
#include <array>
#include <atomic>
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

namespace Audio = Platform::Audio;
constexpr uint32_t NumIns = Audio::NumIns;
constexpr uint32_t NumOuts = Audio::NumOuts;
constexpr uint32_t BlockFrames = Audio::BlockFrames;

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

// Overrun test: the callback also busy-waits for burn_us (every block), or one_shot_us (once)
std::atomic<uint32_t> burn_us{0};
std::atomic<uint32_t> one_shot_us{0};

void burn(uint32_t us) {
	auto end = Platform::ticks() + uint64_t(us) * Platform::ticks_per_sec() / 1'000'000;
	while (Platform::ticks() < end)
		;
}

void process(const int32_t *in, int32_t *out) {
	cycles->start_measurement();

	if (loopback_mode)
		process_loopback(in, out);
	else
		process_audio(in, out);

	if (auto us = one_shot_us.exchange(0))
		burn(us);
	else if (auto us = burn_us.load())
		burn(us);

	cycles->end_measurement();
	auto t = cycles->get_last_measurement_raw();
	if (t > meters.max_cycles)
		meters.max_cycles = t;
}

// Outputs 1-6 = inputs 1-6, outputs 7-8 = sines. Meters the inputs.
void process_audio(const int32_t *in, int32_t *out) {
	constexpr float Fs = Audio::SampleRate;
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
		   unsigned(Audio::SampleRate / 1000),
		   unsigned(BlockFrames));

	static mdrivlib::CycleCounter counter;
	cycles = &counter;

	int codec_addr = Audio::init(process);
	Audio::i2c_scan();
	if (codec_addr < 0) {
		printf("No PCM3168 at 0x44-0x47: loopback test (jumper J1003 pin 35 to pin 38)\n");
		loopback_mode = true;
	} else
		printf("PCM3168 at 0x%02x\n", codec_addr);

	Audio::start();

	auto ticks_per_sec = Platform::ticks_per_sec();
	auto next = Platform::ticks() + ticks_per_sec;
	auto last = Audio::stats();
	auto last_loop = loop;
	uint32_t last_tbcr = Audio::tx_bit_count(), last_rbcr = Audio::rx_bit_count();

	// Overrun test, in seconds 4-7 (a block is 667 us): what each second does to the callback
	struct Stress {
		uint32_t burn_us;
		uint32_t one_shot_us;
		const char *label;
	};
	auto stress = [](uint32_t sec) -> Stress {
		switch (sec) {
			case 4:
				return {550, 0, "callback +550us every block (no overrun)"};
			case 5:
				return {0, 2000, "callback +2ms once (3 blocks late)"};
			case 7:
				return {800, 0, "callback +800us every block (overruns all second)"};
			default:
				return {0, 0, ""};
		}
	};

	for (uint32_t sec = 1;; sec++) {
		auto st_now = stress(sec);
		burn_us = st_now.burn_us;
		one_shot_us = st_now.one_shot_us;

		while (Platform::ticks() < next)
			asm volatile("wfi");
		next += ticks_per_sec;
		burn_us = 0;

		auto st = Audio::stats();
		uint32_t tbcr = Audio::tx_bit_count(), rbcr = Audio::rx_bit_count();
		if (sec == 1)
			printf("Bit clocks: TX %u Hz, RX %u Hz\n", unsigned(tbcr - last_tbcr), unsigned(rbcr - last_rbcr));
		last_tbcr = tbcr;
		last_rbcr = rbcr;
		auto m = meters;
		meters = {};
		auto lp = loop;

		if (sec <= RUN_SECONDS || sec % 10 == 0) {
			printf("%3us: %u blocks, late %u, SAI errors %u, callback %.1f us max. In (dBFS):",
				   unsigned(sec),
				   unsigned(st.blocks - last.blocks),
				   unsigned(st.late - last.late),
				   unsigned(st.sai_errors - last.sai_errors),
				   float(m.max_cycles) / float(mhz));
			for (auto p : m.peak)
				printf(" %.0f", dBFS(p));
			if (st_now.label[0])
				printf("  [%s]", st_now.label);
			printf("\n");
			if (loopback_mode) {
				printf("     Loopback: %u frames good, %u bad, %u silent. Latency %u frames\n",
					   unsigned(lp.good - last_loop.good),
					   unsigned(lp.bad - last_loop.bad),
					   unsigned(lp.silent - last_loop.silent),
					   unsigned(lp.latency));
			}
		}
		last = st;
		last_loop = lp;

		if (sec == RUN_SECONDS)
			printf("Done. (Audio keeps running; stats every 10s)\n");
	}
}
