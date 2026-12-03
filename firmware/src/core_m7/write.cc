#include "console.hh"
#include "drivers/stm32xx.h"
#include "console/console_buffer_writer.hh"
#include "console/uart_log.hh"

namespace
{
// The M7's own UART (console.hh)
void write_uart(const char *ptr, size_t len) {
	for (size_t i = 0; i < len; i++) {
		if (ptr[i] == '\n')
			MetaModule::M7Console::putchar('\r');
		MetaModule::M7Console::putchar(ptr[i]);
	}
}

struct IrqGuard {
	uint32_t primask = __get_PRIMASK();
	IrqGuard() {
		__disable_irq();
	}
	~IrqGuard() {
		__set_PRIMASK(primask);
	}
};

MetaModule::ConsoleBufferWriter<IrqGuard> writer;
} // namespace

// printf() etc. output (pr_err(), pr_info(), ...): to our console buffer (which the A53s send on to the main console),
// or our own UART until there is one
extern "C" int _write(int, char *ptr, int len) {
	MetaModule::UartLog::write_stdout(ptr, len);
	return len;
}

// Also bypasses stdio (MP1's USB console uses this to echo keystrokes from the USB interrupt)
void MetaModule::UartLog::write_stdout(const char *ptr, size_t len) {
	// Never waits for room: the A53s might not be draining the buffers
	if (writer.attached())
		writer.write(ptr, len, false);
	else
		write_uart(ptr, len);
}

void MetaModule::UartLog::use_buffer(ConcurrentBuffer *buffer) {
	writer.attach(buffer);
}

void MetaModule::UartLog::use_direct() {
	writer.detach();
}
