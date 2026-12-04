#pragma once
#include <cstdarg>
#include <cstddef>
#include <cstdio>

struct ConcurrentBuffer;

namespace MetaModule
{

// Console log output for all cores. Each target implements it (MP1: core_a7/uart_log.cc, with the
// UART and DMA details in core_a7/mp1_uart_log.hh).
//
// Each core starts in Direct mode: printf() writes synchronously to the UART.
// During startup each core switches itself to Buffered mode (use_buffer()):
// printf() then just writes into the core's ConcurrentBuffer, and one core
// asynchronously drains all buffers to the UART, or to USB CDC if a console
// host is connected.
struct UartLog {
	// stdout and stderr (via newlib's _write, see src/fs/syscall)
	static void write_stdout(const char *ptr, size_t len);

	// Switch the calling core's printf() to buffered (asynchronous) mode
	static void use_buffer(ConcurrentBuffer *buffer);

	// Back to synchronous blocking UART writes (early-boot default, or to report a crash)
	static void use_direct();

	static void log(const char *format, ...) {
		va_list va;
		va_start(va, format);
		vprintf(format, va);
		va_end(va);
	}
};

} // namespace MetaModule
