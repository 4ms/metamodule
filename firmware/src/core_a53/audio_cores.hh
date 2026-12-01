#pragma once

namespace MetaModule
{
class PatchPlayer;

// The audio cores, 2 and 3 (the engine's aux cores 1 and 2: mdrivlib's MDRIVLIB_SMP_AUX_CORES): they play their
// share of the patch's modules when core 0's audio stream tells them to, and do nothing else. They poll for its
// commands (MDRIVLIB_SMP_POLL), which is quicker than taking an interrupt for each (twice a sample).
// Starts them, and returns once they're polling (or false if one didn't start).
bool start_audio_cores(PatchPlayer &patch_player);

// Called by aux_main() on cores 2 and 3
[[noreturn]] void run_audio_core();

} // namespace MetaModule
