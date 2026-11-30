// Console on UART2 (the EVK's A53 debug UART, the second port of its FT2232/FT4232 USB serial).
// U-Boot (or SPL+BL31) has already set it up at 115200 8N1, so we just write to it.
//
// Provides the hooks the boot and exception code expect (putchar_s, early_puts, early_puthex64,
// early_print_el), newlib's _write/_sbrk, and log(), which all four cores can call.
#include "console.hh"
#include "fsl_device_registers.h"
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <sys/stat.h>

extern "C" void putchar_s(const char c) {
	while (UART2->UTS & UART_UTS_TXFULL_MASK)
		;
	UART2->UTXD = (uint8_t)c;
}

extern "C" void early_puts(const char *s) {
	while (*s) {
		if (*s == '\n')
			putchar_s('\r');
		putchar_s(*s++);
	}
}

extern "C" void early_puthex64(uint64_t v) {
	const char hex[] = "0123456789abcdef";
	putchar_s('0');
	putchar_s('x');
	for (int shift = 60; shift >= 0; shift -= 4)
		putchar_s(hex[(v >> shift) & 0xF]);
}

// Runs before anything else (MMU off)
extern "C" void early_print_el() {
	uint64_t el;
	asm volatile("mrs %0, CurrentEL" : "=r"(el));
	early_puts("\n\nimx8mn-bringup: entered at EL");
	putchar_s('0' + ((el >> 2) & 3));
	early_puts("\n");
}

// A spinlock so lines from different cores don't interleave. Needs the MMU and caches on
// (exclusive load/store), so only use log() from main()/aux_main(), not from early boot code.
static std::atomic_flag console_lock = ATOMIC_FLAG_INIT;

void log(const char *fmt, ...) {
	char buf[256];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof buf, fmt, args);
	va_end(args);

	while (console_lock.test_and_set(std::memory_order_acquire))
		;
	early_puts(buf);
	console_lock.clear(std::memory_order_release);
}

//
// newlib hooks
//
extern "C" int _write(int, const char *ptr, int len) {
	for (int i = 0; i < len; i++) {
		if (ptr[i] == '\n')
			putchar_s('\r');
		putchar_s(ptr[i]);
	}
	return len;
}

extern "C" char _heap_start;
extern "C" char _heap_end;

extern "C" void *_sbrk(ptrdiff_t incr) {
	static char *brk = &_heap_start;
	if (brk + incr > &_heap_end) {
		errno = ENOMEM;
		return (void *)-1;
	}
	char *prev = brk;
	brk += incr;
	return prev;
}

extern "C" int _close(int) {
	return -1;
}
extern "C" int _fstat(int, struct stat *st) {
	st->st_mode = S_IFCHR;
	return 0;
}
extern "C" int _isatty(int) {
	return 1;
}
extern "C" int _lseek(int, int, int) {
	return 0;
}
extern "C" int _read(int, char *, int) {
	return 0;
}

// We link without crti.o/crtbegin.o (-nostartfiles): provide what newlib and the C++ ABI expect from them
extern "C" void _init() {
}
extern "C" void _fini() {
}
extern "C" {
void *__dso_handle = nullptr;
}
