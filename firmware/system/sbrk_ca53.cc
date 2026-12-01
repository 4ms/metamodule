// The A53s' heap for newlib malloc (prox): _A53_HEAP (system/linker/memory_prox.ld), a region of DDR of its own.
// MP2's system/sbrk_ca35.cc without the DDR firewall: the heap is always its own region.
//
// Like MP1's plugin arena slabs, a block can be claimed from the top of the heap region, out of malloc's reach until
// it's released (heap_claim_top()). Big, occasional blocks come from there, so they don't depend on finding a big
// enough hole in malloc's heap each time.
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <malloc.h>

extern char _A53_HEAP[];
extern char _A53_HEAP_END[];

namespace
{
char *const heap_start = _A53_HEAP;
char *const heap_top = _A53_HEAP_END; // end of the heap region
char *heap_end = _A53_HEAP;			  // malloc's heap is heap_start to here
char *heap_limit = _A53_HEAP_END;	  // malloc's heap can grow up to here: above it is claimed

// Locks out malloc (and so sbrk) on the other cores, for claims from the top of the heap
struct HeapLock {
	HeapLock() {
		__malloc_lock(_REENT);
	}
	~HeapLock() {
		__malloc_unlock(_REENT);
	}
};
} // namespace

// Called by malloc, which holds its lock
extern "C" void *_sbrk(ptrdiff_t incr) {
	char *prev_heap_end = heap_end;
	if (incr > (heap_limit - heap_end) || incr < (heap_start - heap_end)) {
		errno = ENOMEM;
		return reinterpret_cast<void *>(-1);
	}

	heap_end += incr;
	return prev_heap_end;
}

size_t get_heap_size() {
	HeapLock lock;
	return size_t(heap_end - heap_start);
}

uintptr_t heap_region_start() {
	return reinterpret_cast<uintptr_t>(heap_start);
}

size_t heap_region_size() {
	return size_t(heap_top - heap_start);
}

// Claim size bytes, aligned to align (a power of 2), at the top of the heap region. One claim at a time. Returns
// nullptr if malloc's heap already reaches into it.
void *heap_claim_top(size_t size, size_t align) {
	HeapLock lock;

	if (heap_limit != heap_top)
		return nullptr;

	auto top = reinterpret_cast<uintptr_t>(heap_top);
	auto start = (top - size) & ~uintptr_t(align - 1);
	auto end = reinterpret_cast<uintptr_t>(heap_end);
	if (size > top - reinterpret_cast<uintptr_t>(heap_start) || start < end)
		return nullptr;

	heap_limit = reinterpret_cast<char *>(start);
	return heap_limit;
}

void heap_release_top(void *ptr) {
	HeapLock lock;
	if (ptr == heap_limit)
		heap_limit = heap_top;
}
