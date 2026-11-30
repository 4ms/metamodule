#pragma once
// The engine (patch_play/multicore_play.hh) includes drivers/smp.hh. The simulator's stubs have one too
// (a single core), so this directory comes first in the engine's include path, and forwards to mdrivlib's.
#include "../../../lib/mdrivlib/target/imx8mn_ca53/drivers/smp.hh"
