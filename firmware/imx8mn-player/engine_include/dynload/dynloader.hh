#pragma once
// The plugin loader: the firmware's, which MP2 uses for AArch64 plugins. The simulator's stubs have a
// dynload/dynloader.hh that only pretends to load, so this forwards to the firmware's.
#include "../../../src/dynload/dynloader.hh"
