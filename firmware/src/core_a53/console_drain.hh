#pragma once
#include "console.hh"
#include "conf/hsem_conf.hh"
#include "console/console_buffer_reader.hh"
#include "console/console_routing.hh"
#include "drivers/hsem.hh"
#include "drivers/system_reg.hh"
#include <array>

namespace MetaModule
{

// Sends all cores' console buffers (A53 core 0, A53 core 1, the M7) to the console UART (UART2, which U-Boot set up),
// unless the USB console is sending them (see console_routing.hh). MP2's ConsoleDrain (core_m33/console_drain.hh),
// but on the A53s (core 0's main loop), not the coprocessor: TF-A gives UART2 to the A53s only (in the RDC), and the
// M7 can't reach it. The main loop tops up the UART's FIFO. Adds a \r before each \n, as direct writes do.
// (Core 1 reads the UART's RX: see console_keys.hh)
class ConsoleDrain {
public:
	ConsoleDrain(std::array<ConcurrentBuffer *, ConsoleBufferReader::NumBuffers> buffers)
		: reader{buffers} {
	}

	void process() {
		if (ConsoleRouting::usb_console_active) {
			usb_was_active = true;
			return;
		}
		if (usb_was_active) {
			usb_was_active = false;
			// The USB console already sent everything up to here
			reader.resync();
			pos = len = 0;
		}

		if (pos >= len) {
			pos = 0;
			len = reader.next_chunk(chunk);
			if (len == 0)
				return;
		}

		// Cores still writing to the UART directly (early startup) hold this too. And so does this core's own direct
		// output: from an interrupt handler (e.g. a module's async task printing), which waits for the lock. So no
		// interrupts while we hold it, or the handler would wait for us, and we for it. (We hold it only to top up
		// the FIFO, without waiting.)
		auto daif = mdrivlib::read_daif();
		asm volatile("msr daifset, #3" ::: "memory");

		using UartSem = mdrivlib::HWSemaphore<UartLock>;
		if (UartSem::lock(UartLockM4Drain) != mdrivlib::HWSemaphoreFlag::LockedOk) {
			mdrivlib::write_daif(daif);
			return;
		}

		while (pos < len && !A53Console::tx_full()) {
			auto c = chunk[pos];
			if (c == '\n' && !sent_cr) {
				A53Console::put('\r');
				sent_cr = true;
				continue;
			}
			sent_cr = false;
			A53Console::put(c);
			pos++;
		}

		UartSem::unlock(UartLockM4Drain);
		mdrivlib::write_daif(daif);
	}

private:
	ConsoleBufferReader reader;
	std::array<uint8_t, 256> chunk;
	size_t pos = 0;
	size_t len = 0;
	bool sent_cr = false;
	bool usb_was_active = false;
};

} // namespace MetaModule
