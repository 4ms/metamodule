// prox versions of the plugin memory arena (src/memory/plugin_arena.cc) and abort rescue (system/abort_rescue.cc),
// as MP2's (core_a35/no_plugins.cc): there's neither yet. Plugins allocate from the firmware's heap (their malloc
// etc. are the firmware's), and a plugin that aborts isn't rescued.
#include "memory/plugin_arena.hh"
#include "pr_dbg.hh"
#include "system/abort_rescue.hh"
#include <algorithm>
#include <cstdint>

// system/sbrk_ca53.cc
void *heap_claim_top(size_t size, size_t align);
void heap_release_top(void *ptr);
size_t get_heap_size();

namespace MetaModule
{

namespace PluginArena
{

namespace
{
void *dev_drive_mem = nullptr;
} // namespace

// Without an arena, the only user of these is the developer drive (fs/dev_drive.hh), one allocation at a time. Its
// memory comes from the top of the heap region, like MP1's arena slabs (from malloc, a 16MB block fragments the
// heap, and soon there's no hole big enough for it). The M7 serves the drive to the computer, reading and writing
// its memory (the M7 doesn't cache it: see core_m7/system_init.cc).
void *alloc_aligned(size_t align, size_t size) {
	if (dev_drive_mem)
		return nullptr;

	auto *mem = heap_claim_top(size, std::max<size_t>(align, 64));
	if (!mem) {
		pr_err("DevDrive: the heap (%zu bytes) reaches into the top %zu bytes of its region\n", get_heap_size(), size);
		return nullptr;
	}

	dev_drive_mem = mem;
	return mem;
}

void free(void *ptr) {
	if (!ptr || ptr != dev_drive_mem)
		return;

	heap_release_top(ptr);
	dev_drive_mem = nullptr;
}

// No arena: plugins' allocations aren't redirected
void *allocator_redirect(std::string_view) {
	return nullptr;
}

bool contains(void const *) {
	return false;
}

size_t used_bytes() {
	return 0;
}

size_t peak_bytes() {
	return 0;
}

size_t claimed_bytes() {
	return 0;
}

} // namespace PluginArena

AbortRescue::~AbortRescue() = default;

void AbortRescue::arm() {
}

void abort_rescue_try(const char *) {
}

} // namespace MetaModule
