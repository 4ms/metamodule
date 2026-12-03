#include "console.hh"
#include "conf/console_uart_conf.hh"
#include "conf/hsem_conf.hh"
#include "console/console_buffer_writer.hh"
#include "console/console_routing.hh"
#include "console/uart_log.hh"
#include "drivers/hsem.hh"
#include "drivers/system_reg.hh"
#include <algorithm>
#include <array>

// prox version of core_a35/console.cc: the i.MX UART, which U-Boot set up

namespace MetaModule::A53Console
{

namespace
{
struct UartRegs {
	volatile uint32_t URXD; // 0x00
	uint32_t reserved0[15];
	volatile uint32_t UTXD; // 0x40
	uint32_t reserved1[15];
	volatile uint32_t UCR1; // 0x80
	volatile uint32_t UCR2;
	volatile uint32_t UCR3;
	volatile uint32_t UCR4;
	volatile uint32_t UFCR;
	volatile uint32_t USR1;
	volatile uint32_t USR2;
	volatile uint32_t UESC;
	volatile uint32_t UTIM;
	volatile uint32_t UBIR;
	volatile uint32_t UBMR;
	volatile uint32_t UBRC;
	volatile uint32_t ONEMS;
	volatile uint32_t UTS; // 0xB4
};
constexpr uint32_t UTS_TXFULL = 1u << 4;
constexpr uint32_t USR2_RDR = 1u << 0;
constexpr uint32_t USR2_ORE = 1u << 1;
constexpr uint32_t URXD_CHARRDY = 1u << 15;

UartRegs &uart() {
	return *reinterpret_cast<UartRegs *>(ConsoleUartBase);
}

void putchar(char c) {
	while (uart().UTS & UTS_TXFULL)
		;
	uart().UTXD = uint8_t(c);
}

bool hsem_ready = false;

struct Lock {
	using UartSem = mdrivlib::HWSemaphore<UartLock>;

	Lock() {
		if (hsem_ready) {
			while (UartSem::lock(proc_id()) != mdrivlib::HWSemaphoreFlag::LockedOk)
				;
		}
	}

	~Lock() {
		if (hsem_ready)
			UartSem::unlock(proc_id());
	}

	// UartLockA7Core0/1: cores 2 and 3 share core 1's (they print little, from their main loops)
	static uint32_t proc_id() {
		return std::min<uint32_t>(mdrivlib::get_core_id(), UartLockA7Core1);
	}
};

// Masks IRQs and FIQs (handlers can nest: see vectors.S)
struct IrqGuard {
	uint64_t daif = mdrivlib::read_daif();
	IrqGuard() {
		asm volatile("msr daifset, #3" ::: "memory");
	}
	~IrqGuard() {
		mdrivlib::write_daif(daif);
	}
};

// Cores 0's and 1's (cores 2 and 3 write to the UART directly)
ConsoleBufferWriter<IrqGuard> core0_writer;
ConsoleBufferWriter<IrqGuard> core1_writer;

ConsoleBufferWriter<IrqGuard> *this_core_writer() {
	switch (mdrivlib::get_core_id()) {
		case 0:
			return &core0_writer;
		case 1:
			return &core1_writer;
		default:
			return nullptr;
	}
}

void write_uart(const char *ptr, size_t len) {
	Lock lock;
	for (size_t i = 0; i < len; i++) {
		if (ptr[i] == '\n')
			putchar('\r');
		putchar(ptr[i]);
	}
}
} // namespace

void init() {
}

void use_hsem_lock() {
	hsem_ready = true;
}

void write(const char *str) {
	Lock lock;
	while (*str)
		putchar(*str++);
}

bool tx_full() {
	return uart().UTS & UTS_TXFULL;
}

void put(char c) {
	uart().UTXD = uint8_t(c);
}

namespace
{
bool use_buffers = false;
}

void enable_buffers() {
	use_buffers = true;
}

bool buffers_enabled() {
	return use_buffers;
}

bool receive(uint8_t &c) {
	// Characters that arrived while the RX FIFO was full are lost: clear the overrun flag
	if (uart().USR2 & USR2_ORE)
		uart().USR2 = USR2_ORE;
	if (!(uart().USR2 & USR2_RDR))
		return false;
	auto rx = uart().URXD;
	if (!(rx & URXD_CHARRDY))
		return false;
	c = uint8_t(rx);
	return true;
}

} // namespace MetaModule::A53Console

// printf() etc. output (pr_err(), pr_info(), ...): newlib's _write() calls this for stdout and stderr
// (src/fs/syscall)
void MetaModule::UartLog::write_stdout(const char *ptr, size_t len) {
	using namespace MetaModule::A53Console;
	auto *writer = this_core_writer();
	// Core 0 empties the buffers into the UART (console_drain.hh), so it writes to the UART directly, except while
	// the USB console (on the M7) is emptying them instead
	bool buffered = writer && writer->attached() &&
					(mdrivlib::get_core_id() != 0 || MetaModule::ConsoleRouting::usb_console_active);
	if (buffered)
		writer->write(ptr, len, true);
	else
		write_uart(ptr, len);
}

void MetaModule::UartLog::use_buffer(ConcurrentBuffer *buffer) {
	if (auto *writer = MetaModule::A53Console::this_core_writer())
		writer->attach(buffer);
}

void MetaModule::UartLog::use_direct() {
	if (auto *writer = MetaModule::A53Console::this_core_writer())
		writer->detach();
}

// Early console (before C++ static constructors and the MMU), for mdrivlib's startup and exception handlers
// (boot/startup_ca53.s, vectors.S, esr_decode.cc): direct UART writes
extern "C" void putchar_s(const char c) {
	MetaModule::A53Console::putchar(c);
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
