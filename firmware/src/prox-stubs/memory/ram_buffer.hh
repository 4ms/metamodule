#pragma once
#include <cstdint>
#include <span>

namespace MetaModule
{

namespace StaticBuffers
{
// In shared memory (src/core_a53/static_buffers.cc), since the M7 reads files into it
extern std::span<uint8_t> fw_buffer;
} // namespace StaticBuffers

// prox version of src/memory/ram_buffer.hh: the buffer for loading files (as MP2's)
inline std::span<uint8_t> get_ram_buffer() {
	return StaticBuffers::fw_buffer;
}

} // namespace MetaModule
