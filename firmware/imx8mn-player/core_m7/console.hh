#pragma once
// The M7's console: UART4 (the EVK's second USB serial port), 115200 8N1. printf() goes to it.
#include <cstdint>

namespace Console
{

// Sets up UART4's pins and the UART. Its clock (UART4_CLK_ROOT, 80MHz) is set up by the A53s, before they start the
// M7.
void init();

void putchar(char c);

} // namespace Console
