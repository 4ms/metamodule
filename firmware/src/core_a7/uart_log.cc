#include "mp1_uart_log.hh"
#include "console/console_buffer_writer.hh"
#include "conf/hsem_conf.hh"
#include "drivers/hsem.hh"
#include "drivers/rcc.hh"
#include <algorithm>
#include <array>
#include <cstdio>

namespace MetaModule
{

namespace
{
uint32_t core_id() {
	// The A7 instance of UartLog serves two cores; the M4 instance uses index 0
#ifdef CORE_CA7
	return std::min<uint32_t>(__get_MPIDR() & 0xFF, Mp1UartLog::NumCores - 1);
#else
	return 0;
#endif
}

bool spin_lock() {
#ifdef CORE_CA7
	auto cid = __get_MPIDR() & 0xFF;
#else
	auto cid = uint32_t{UartLockM4Direct};
#endif
	uint32_t tmout = 800'000'000;
	while (mdrivlib::HWSemaphore<UartLock>::lock(cid) != mdrivlib::HWSemaphoreFlag::LockedOk) {
		if (--tmout == 0)
			return false;
	}
	return true;
}

void unlock() {
#ifdef CORE_CA7
	auto cid = __get_MPIDR() & 0xFF;
#else
	auto cid = uint32_t{UartLockM4Direct};
#endif
	mdrivlib::HWSemaphore<UartLock>::unlock(cid);
}

// Masks this core's interrupts while it exists
struct IrqGuard {
#ifdef CORE_CA7
	uint32_t irqs_were_masked = __get_CPSR() & CPSR_I_Msk;
#else
	uint32_t irqs_were_masked = __get_PRIMASK();
#endif
	IrqGuard() {
		__disable_irq();
	}
	~IrqGuard() {
		if (!irqs_were_masked)
			__enable_irq();
	}
};

// Each core's writer into its console buffer (attached by use_buffer())
std::array<ConsoleBufferWriter<IrqGuard>, Mp1UartLog::NumCores> writers;

} // namespace

void Mp1UartLog::init() {
	uart_regs();
}

USART_TypeDef *Mp1UartLog::uart_regs() {
#ifdef CORE_CA7
	return log_uart.uart();
#else
	// Let A7 enable UART, M4 just enables the clock
	[[maybe_unused]] static bool once = [] {
		mdrivlib::core_m4::RCC_Enable::UART7_::set();
		return true;
	}();
	return reinterpret_cast<USART_TypeDef *>(LogUartConfig.base_addr);
#endif
}

void Mp1UartLog::putchar(char c) {
	auto uart = uart_regs();
	uart->TDR = c;
	while ((uart->ISR & USART_ISR_TXFE) == 0)
		;
}

void UartLog::use_buffer(ConcurrentBuffer *buffer) {
	writers[core_id()].attach(buffer);
}

void UartLog::use_direct() {
	writers[core_id()].detach();
}

void Mp1UartLog::puts(const char *ptr) {
	if (spin_lock()) {
		while (*ptr) {
			Mp1UartLog::putchar(*ptr++);
		}
		unlock();
	}
}

void Mp1UartLog::write_uart(const char *ptr, size_t len) {
	if (spin_lock()) {
		for (auto idx = 0u; idx < len; idx++) {
			Mp1UartLog::putchar(*ptr++);
		}
		unlock();
	}
}

void UartLog::write_stdout(const char *ptr, size_t len) {
	auto &writer = writers[core_id()];
	if (writer.attached()) {
		// The A7 can wait for the M4 to make room for a long write. The M4 drains the buffers, so it can't.
#ifdef CORE_CA7
		writer.write(ptr, len, true);
#else
		writer.write(ptr, len, false);
#endif
	} else
		Mp1UartLog::write_uart(ptr, len);
}

// This is used for bypassing write() and going direct to UART
extern "C" void _putchar(char c) {
	Mp1UartLog::putchar(c);
}

} // namespace MetaModule
