#pragma once
#include "conf/console_uart_conf.hh"
#include "console/uart_log.hh"
#include "drivers/lazy_uart.hh"
#include "drivers/uart_conf.hh"

namespace MetaModule
{

// MP1's console UART, under UartLog (console/uart_log.hh). Both are implemented in uart_log.cc.
//
// Direct writes are blocking, and shared between the cores via a hardware semaphore.
// Buffered writes go through console/console_buffer_writer.hh, and the M4 drains all the buffers
// (core_m4/uart_console_drain.hh).
struct Mp1UartLog {
private:
	static inline mdrivlib::LazyUart<LogUartConfig> log_uart;

public:
	// Console buffer writers (uart_log.cc): one per core. The A7 image and the M4 image each have their own
	// (uart_log.cc is linked into both). The M4 only uses the first.
	static constexpr size_t NumCores = 2;

	Mp1UartLog() {
		init();
	}

	static void init();

	// Raw register access for the non-blocking drain (M4)
	static USART_TypeDef *uart_regs();

	static void putchar(char c);

	static void puts(const char *ptr);

	static void write_uart(const char *ptr, size_t len);
};
} // namespace MetaModule
