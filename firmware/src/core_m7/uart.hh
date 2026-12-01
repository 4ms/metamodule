#pragma once
#include <cstdint>

// The i.MX UART registers the M7 uses: the console (conf/console_uart_conf.hh), which U-Boot set up for the A53s
namespace MetaModule::ImxUart
{
struct Regs {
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

inline Regs &regs(uintptr_t base) {
	return *reinterpret_cast<Regs *>(base);
}
} // namespace MetaModule::ImxUart
