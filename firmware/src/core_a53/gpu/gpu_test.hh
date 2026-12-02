#pragma once
#include <cstdint>

namespace MetaModule
{
// The GPU bring-up tests (gpu_test.cc). band_height: the rows above and below the GUI, which the GPU draws in.
bool run_gpu_tests(uint32_t *framebuffer, uint32_t width, uint32_t height, uint32_t band_height);
} // namespace MetaModule
