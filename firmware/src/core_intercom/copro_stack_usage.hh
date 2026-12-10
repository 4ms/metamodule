#pragma once
#include <cstdint>

namespace MetaModule
{

// The coprocessor's stack usage (MP1: the M4's), for the System Info page. Each target defines
// copro_stack_usage() (MP1: core_a7/copro_stack_usage.cc).
struct CoproStackUsage {
	uint32_t unused;
	uint32_t used;
	uint32_t total;
};

CoproStackUsage copro_stack_usage();

} // namespace MetaModule
