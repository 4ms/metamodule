#pragma once

#include "util/lockfree_fifo_spsc.hh"
#include <cstdint>
#include <span>

class BufferedUSART2 {
public:
	static void init();
	static void deinit();

	static bool setBaudrate(uint32_t);

	// Queue bytes for transmission. Only wait if the TX buffer is full.
	static void transmit(std::span<const uint8_t>);
	// Sends queued bytes: call it regularly from the same context as transmit()
	static void process_tx();
	static std::optional<uint8_t> receive();

	static bool detectedOverrunSinceLastCall() {
		if (overrunDetected) {
			overrunDetected = false;
			return true;
		}
		return false;
	}

private:
	static void initPeripheral();
	static void init_tx_dma();

private:
	static LockFreeFifoSpsc<uint8_t, 32 * 1024> queue;

	static std::atomic_bool overrunDetected;
};
