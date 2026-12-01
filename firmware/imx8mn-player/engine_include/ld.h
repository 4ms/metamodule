#pragma once
// The player's memory map, for the engine and the plugin loader (in place of the simulator's stubs/ld.h), as
// MP2's src/mp2-stubs/ld.h has it.
#include <cstddef>
#include <cstdint>

// The heap: from the end of the image to the end of the player's DDR region (linker.ld, system.cc)
size_t heap_region_size();
#define A7_HEAP_SZ heap_region_size()

// The RAM disk (plugins' files go there): conf/ramdisk_conf.hh's size, which is MP1's
inline constexpr uint32_t VIRTDRIVE_SZ = 60 * 1024 * 1024;

// The table of symbols plugins can use (.symlist in linker.ld, filled in after linking: see CMakeLists.txt)
extern char _A7_SYMS[];
extern char _A7_SYMS_END[];
static const uintptr_t A7_SYMS = reinterpret_cast<uintptr_t>(_A7_SYMS);
static const size_t A7_SYMS_SZ = size_t(_A7_SYMS_END - _A7_SYMS);
