#pragma once
#include "conf/console_uart_conf.hh"
#include "conf/hsem_conf.hh"
#include "console/console_buffer_reader.hh"
#include "console/console_routing.hh"
#include "core_intercom/shared_index.hh"
#include "drivers/hsem.hh"
#include "drivers/stm32xx.h"
#include "uart.hh"
#include <array>

namespace MetaModule
{

// Sends all cores' console buffers (A53 core 0, A53 core 1, the M7) to the console UART (UART2, which U-Boot set up),
// unless the USB console is sending them (see console_routing.hh). MP2's ConsoleDrain (core_m33/console_drain.hh):
// the main loop tops up the UART's FIFO. Adds a \r before each \n, as direct writes do.
//
// TF-A gives UART2 to the A53s only (in the RDC): they give it to us too, once we've started, and then say so in the
// shared index (core_a53/copro.hh). Until then, this does nothing.
// (A53 core 1 reads the UART's RX: see core_a53/console_keys.hh)
class ConsoleDrain {
public:
	ConsoleDrain(std::array<ConcurrentBuffer *, ConsoleBufferReader::NumBuffers> buffers)
		: reader{buffers} {
	}

	void process() {
		if (!uart_ready()) {
			// The buffers fill up meanwhile: start with what's in them then
			return;
		}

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

		// The A53s hold this while they write to the UART directly (before the buffers, and cores 2 and 3, which
		// write to it from their audio loops). So no interrupts while we hold it, so they never wait long. (We hold it
		// only to top up the FIFO, without waiting.)
		auto primask = __get_PRIMASK();
		__disable_irq();

		using UartSem = mdrivlib::HWSemaphore<UartLock>;
		if (UartSem::lock(UartLockM4Drain) != mdrivlib::HWSemaphoreFlag::LockedOk) {
			__set_PRIMASK(primask);
			return;
		}

		auto &uart = ImxUart::regs(ConsoleUartBase);
		while (pos < len && !(uart.UTS & ImxUart::UTS_TXFULL)) {
			auto c = chunk[pos];
			if (c == '\n' && !sent_cr) {
				uart.UTXD = '\r';
				sent_cr = true;
				continue;
			}
			sent_cr = false;
			uart.UTXD = c;
			pos++;
		}

		UartSem::unlock(UartLockM4Drain);
		__set_PRIMASK(primask);
	}

private:
	bool uart_ready() {
		if (!have_uart && shared_index().copro_has_console_uart) {
			// Our clock gate setting for UART2 (CCGR74: each RDC domain has its own, and a write only changes the
			// writer's). The A53s' is on, but don't depend on it: an access with the gate off never completes.
			CCM->CCGR[ConsoleUartCcgr].CCGR_SET = 0x3333;
			have_uart = true;
		}
		return have_uart;
	}

	ConsoleBufferReader reader;
	std::array<uint8_t, 256> chunk;
	size_t pos = 0;
	size_t len = 0;
	bool sent_cr = false;
	bool usb_was_active = false;
	bool have_uart = false;
};

} // namespace MetaModule
