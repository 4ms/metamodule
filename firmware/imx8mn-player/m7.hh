#pragma once
// The Cortex-M7 (m7.cc)

namespace M7
{

// Loads the M7 firmware embedded in the image (core_m7) to the M7's ITCM and starts it, as MP2's A35 starts its
// M33 (src/core_a35/copro.hh). Prints how it went: when its reset handler ran and it reached main(), and how fast
// it runs (its cycle counter, against the A53s' timer). Returns false if it didn't reach main().
bool start();

} // namespace M7
