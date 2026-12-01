#include "console.hh"
#include "drivers/stm32xx.h"

namespace MetaModule::M7Console
{

namespace
{
constexpr uint32_t RefClockHz = 80'000'000; // UART4_CLK_ROOT: SYSTEM_PLL1 / 10 (core_a53/copro.hh)
constexpr uint32_t Baud = 115200;

// The pads (as NXP's EVK examples set them: pin_mux.c): UART4_RXD and UART4_TXD, ALT0, drive strength 6, fast slew
void init_pins() {
	constexpr uint32_t PadConfig = IOMUXC_SW_PAD_CTL_PAD_DSE(6) | IOMUXC_SW_PAD_CTL_PAD_FSEL(2);
	*reinterpret_cast<volatile uint32_t *>(0x3033024C) = 0;			// SW_MUX_CTL_PAD_UART4_RXD: UART4_RX
	*reinterpret_cast<volatile uint32_t *>(0x3033050C) = 2;			// UART4_RX_SELECT_INPUT: the UART4_RXD pad
	*reinterpret_cast<volatile uint32_t *>(0x303304B4) = PadConfig; // SW_PAD_CTL_PAD_UART4_RXD
	*reinterpret_cast<volatile uint32_t *>(0x30330250) = 0;			// SW_MUX_CTL_PAD_UART4_TXD: UART4_TX
	*reinterpret_cast<volatile uint32_t *>(0x303304B8) = PadConfig; // SW_PAD_CTL_PAD_UART4_TXD
}
} // namespace

void init() {
	init_pins();

	auto uart = UART4;
	uart->UCR1 = 0;
	// Software reset (SRST is active low), and wait for it to finish
	uart->UCR2 = 0;
	while ((uart->UCR2 & UART_UCR2_SRST_MASK) == 0)
		uart->UCR2 = UART_UCR2_SRST_MASK;

	// 8 data bits, no parity, 1 stop bit, ignore RTS, TX and RX on
	uart->UCR2 = UART_UCR2_SRST_MASK | UART_UCR2_WS_MASK | UART_UCR2_IRTS_MASK | UART_UCR2_TXEN_MASK |
				 UART_UCR2_RXEN_MASK;
	uart->UCR3 = UART_UCR3_RXDMUXSEL_MASK; // (must be set)
	// Reference clock = the module clock / 1 (RFDIV = 0b101); TX FIFO trigger 2, RX FIFO trigger 1
	uart->UFCR = UART_UFCR_RFDIV(5) | UART_UFCR_TXTL(2) | UART_UFCR_RXTL(1);
	// Baud = ref / (16 * (UBMR + 1) / (UBIR + 1)): 80MHz * 1152 / (16 * 50000) = 115200
	static_assert(uint64_t(RefClockHz) * 1152 / (16 * 50000) == Baud);
	uart->UBIR = 1152 - 1;
	uart->UBMR = 50000 - 1;
	uart->ONEMS = RefClockHz / 1000;
	uart->UCR1 = UART_UCR1_UARTEN_MASK;
}

} // namespace MetaModule::M7Console
