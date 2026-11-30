#pragma once
// The engine times modules (to balance them across cores) with mdrivlib::CycleCounter. The simulator's
// stubs have one too, so this forwards to mdrivlib's (target/imx8mn_ca53/drivers/cycle_counter.cc: the
// PMU cycle counter).
#include "../../../lib/mdrivlib/drivers/cycle_counter.hh"
