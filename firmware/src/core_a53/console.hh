#pragma once
#include <cstdint>

// The console UART (conf/console_uart_conf.hh). printf() etc. write to it, or (once the M7 runs) to this core's
// console buffer, which core 0's main loop sends on (console_drain.hh). Same as MP2's (core_a35/console.hh).
namespace MetaModule::A53Console
{

// U-Boot has set up the UART: this only makes sure it's on
void init();

// Once the HSEM is initialized: lock the UART semaphore while writing, since the console drain also writes to it
void use_hsem_lock();

void write(const char *str);

// Reads a received character, if there is one
bool receive(uint8_t &c);

// For the console drain (console_drain.hh), which holds the UART semaphore itself
bool tx_full();
void put(char c);

// Once the M7 runs: core 1 writes to its console buffer (UartLog::use_buffer()), as the M7 does, and core 0 sends
// them on to the UART (console_drain.hh). Core 0 keeps writing to the UART directly: it's the one that empties the
// buffers, so it can't wait for room in its own. Except while the USB console (on the M7) is emptying them: then core
// 0 writes to its buffer too (console/console_routing.hh).
void enable_buffers();
bool buffers_enabled();

} // namespace MetaModule::A53Console
