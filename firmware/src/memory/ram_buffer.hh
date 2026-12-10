#pragma once
#include <cstdint>
#include <span>

namespace MetaModule
{

// Non-cacheable RAM buffer for loading files. Each target defines it (MP1: core_a7/static_buffers.cc, from its
// FW buffer region).
std::span<uint8_t> get_ram_buffer();

} // namespace MetaModule
