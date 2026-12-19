#pragma once
#include <cstdint>

namespace MetaModule
{
// The console: UART2 (on p1, the SOM adapter's J8), set up by U-Boot (115200 8N1). TF-A gives it to the A53s only (in
// the RDC). Once the M7 runs, they give it to the M7 too, which sends all cores' console buffers to it
// (src/core_a53/copro.hh, src/core_m7/console_drain.hh). The A53s still write to it directly before that, and read
// its RX (src/core_a53/console.cc).
constexpr uintptr_t ConsoleUartBase = 0x30890000; // UART2
constexpr unsigned ConsoleUartIRQn = 59;		  // UART2_IRQn (GIC INTID on the A53s)
constexpr unsigned ConsoleUartRdcPeriph = 105;	  // kRDC_Periph_UART2: its RDC_PDAPn
constexpr unsigned ConsoleUartCcgr = 74;		  // CCM_CCGR74: UART2's clock gate

// The M7's own UART, for its early output and faults: UART4 (on the UART4_TXD/RXD pads), which TF-A gives to
// the M7 (src/core_m7/console.hh)
constexpr uintptr_t M7DebugUartBase = 0x30A60000; // UART4
} // namespace MetaModule
