#pragma once
#include "conf/ramdisk_conf.hh"
#include <cstddef>
#include <cstdint>

// prox version of src/ld.h: the memory map, from system/linker/memory_prox.ld (for the A53s and the M7), and the
// MP1 names that shared code uses. (MP2's is src/mp2-stubs/ld.h.)

// Defined in linker scripts:

extern char _A53_IMAGE[];
extern char _A53_IMAGE_END[];

extern char _A53_HEAP[];
extern char _A53_HEAP_SZ[];
extern char _A53_HEAP_END[];

extern char _M7_REGION[];
extern char _M7_REGION_SZ[];
extern char _M7_REGION_END[];

extern char _SHAREDMEM[];
extern char _SHAREDMEM_SZ[];
extern char _SHAREDMEM_END[];

extern char _DMABUF[];
extern char _DMABUF_SZ[];

extern char _FRAMEBUF[];
extern char _FRAMEBUF_SZ[];

static const uintptr_t A53_IMAGE = (uintptr_t)_A53_IMAGE;

static const uintptr_t A53_HEAP = (uintptr_t)_A53_HEAP;
static const size_t A53_HEAP_SZ = (size_t)_A53_HEAP_SZ;

static const uintptr_t M7_REGION = (uintptr_t)_M7_REGION;
static const size_t M7_REGION_SZ = (size_t)_M7_REGION_SZ;
static const uintptr_t M7_REGION_END = (uintptr_t)_M7_REGION_END;

static const uintptr_t SHAREDMEM = (uintptr_t)_SHAREDMEM;
static const size_t SHAREDMEM_SZ = (size_t)_SHAREDMEM_SZ;

static const uintptr_t DMABUF = (uintptr_t)_DMABUF;
static const size_t DMABUF_SZ = (size_t)_DMABUF_SZ;

static const uintptr_t FRAMEBUF = (uintptr_t)_FRAMEBUF;
static const size_t FRAMEBUF_SZ = (size_t)_FRAMEBUF_SZ;

// MP1 names, for shared code:

// The RamDisk is an ordinary object, sized by its conf
static constexpr uint32_t VIRTDRIVE_SZ = RamDiskSizeBytes;

// The A53s' heap (system/sbrk_ca53.cc)
size_t heap_region_size();
#define A7_HEAP_SZ heap_region_size()

// The table of symbols plugins can use (.symlist), filled in after linking (cmake/imx8m.cmake)
extern char _A7_SYMS[];
extern char _A7_SYMS_END[];
static const uintptr_t A7_SYMS = reinterpret_cast<uintptr_t>(_A7_SYMS);
static const size_t A7_SYMS_SZ = size_t(_A7_SYMS_END - _A7_SYMS);
