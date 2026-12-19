#pragma once
#include "conf/console_uart_conf.hh"
#include "uart.hh"
#include <cstdint>

// The M7's own console: UART4 (conf/console_uart_conf.hh: M7DebugUartBase), for its early output (before it
// switches to its console buffer, which it sends on to the main console: console_drain.hh) and its fault reports.
// TF-A gives UART4 to the M7 in the RDC, and the main console's UART2 to the A53s only (until they share it).
// (MP2's M33 writes to the main console directly: core_m33/console.hh.)

namespace MetaModule::M7Console
{

// Sets up UART4 (115200 8N1) and its pads. The A53s have set its clock (core_a53/copro.hh).
void init();

inline void putchar(char c) {
	auto &uart = ImxUart::regs(M7DebugUartBase);
	while (uart.UTS & ImxUart::UTS_TXFULL)
		;
	uart.UTXD = uint8_t(c);
}

inline void print(const char *s) {
	while (*s) {
		if (*s == '\n')
			putchar('\r');
		putchar(*s++);
	}
}

} // namespace MetaModule::M7Console
