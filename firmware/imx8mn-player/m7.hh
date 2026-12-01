#pragma once
// The Cortex-M7 (m7.cc)
#include <cstdint>

namespace M7
{

// Sets up the M7's clocks (600MHz, and its console UART's), loads the M7 firmware embedded in the image (core_m7)
// to its ITCM and starts it, as MP2's A35 starts its M33 (src/core_a35/copro.hh). Then sets up messages with it
// (the MU). Prints how it went: when its reset handler ran and it reached main(), and how fast it runs (its cycle
// counter, against the A53s' timer). Returns false if it didn't reach main().
bool start();

// Messages: one 32-bit word at a time each way, on MU channel 0. The M7 answers each one with the word + 1.
// Sends msg, waiting until the M7 has read the last one (up to timeout_us). Returns false if it timed out.
bool send(uint32_t msg, uint32_t timeout_us = 1000);

// Called (in the MU interrupt, on core 0) with each message from the M7
using Receiver = void (*)(uint32_t msg);
void set_receiver(Receiver receiver);

// Sends num messages, one at a time, each after the M7's answer to the last. Prints the round-trip times.
void test_messages(unsigned num);

} // namespace M7
