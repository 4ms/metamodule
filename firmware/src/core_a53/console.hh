#pragma once
#include <cstdint>

// The console UART (conf/console_uart_conf.hh). printf() etc. write to it, or (once the M7 runs) to this core's
// console buffer, which the M7 sends on (core_m7/console_drain.hh). Same as MP2's (core_a35/console.hh).
// (Cores 2 and 3 always write to the UART directly: they print little, from their audio loops.)
namespace MetaModule::A53Console
{

// U-Boot has set up the UART: this only makes sure it's on
void init();

// Once the HSEM is initialized: lock the UART semaphore while writing, since the M7's console drain also writes to it
void use_hsem_lock();

void write(const char *str);

// Reads a received character, if there is one
bool receive(uint8_t &c);

// Once the M7 runs and has the UART (core_a53/copro.hh): cores 0 and 1 write to their console buffers
// (UartLog::use_buffer()), as the M7 does, and the M7 sends them on to the UART, or to the USB console
// (console/console_routing.hh).
void enable_buffers();
bool buffers_enabled();

} // namespace MetaModule::A53Console
