#pragma once
// The MU (Messaging Unit), for messages between the A53s and the M7. Shared by both (core_m7, m7.cc).
//
// It has two sides: the A53s' (MU_A, 0x30AA0000) and the M7's (MU_B, 0x30AB0000). A word written to one side's
// transmit register n arrives in the other side's receive register n, setting its RFn flag (and interrupting, with
// RIEn). Reading it clears the flag, and sets the sender's TEn (transmit register empty) again.
#include <cstdint>

namespace MU
{

struct Regs {
	volatile uint32_t TR[4]; // transmit
	volatile uint32_t RR[4]; // receive
	volatile uint32_t SR;	 // status
	volatile uint32_t CR;	 // control
};

constexpr uintptr_t A53Side = 0x30AA0000; // (Linux: mailbox@30aa0000, SPI 88)
constexpr uintptr_t M7Side = 0x30AB0000;

// SR and CR: bit (n) for channel n (0-3). The A53s and the M7 use channel 0.
constexpr uint32_t SR_RF(unsigned n) { // receive register n full
	return 1u << (27 - n);
}
constexpr uint32_t SR_TE(unsigned n) { // transmit register n empty
	return 1u << (23 - n);
}
constexpr uint32_t CR_RIE(unsigned n) { // interrupt when receive register n fills
	return 1u << (27 - n);
}

inline Regs &a53_side() {
	return *reinterpret_cast<Regs *>(A53Side);
}
inline Regs &m7_side() {
	return *reinterpret_cast<Regs *>(M7Side);
}

} // namespace MU
