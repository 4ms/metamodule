#pragma once
#include "ff.h"
#include <atomic>
#include <cstddef>
#include <cstdlib>

namespace MetaModule
{

// Memory for FatFS with FF_USE_LFN == 3 (ff_memalloc/ff_memfree in diskio.cc).
// FatFS asks for two kinds of blocks: the LFN working buffer in every call that takes a path, and a buffer of up
// to 32 KB in dir_clear(), to clear a new directory's cluster with multi-sector writes. Each gets its own buffer
// that is kept and reused, so these calls don't allocate. A request that doesn't fit, or comes while its buffer is
// in use, gets plain malloc().
class FatFsMemory {
public:
	// As in ffconf.h: the LFN working buffer, plus the directory entry block scratchpad for exFAT
	static constexpr size_t LfnBufSize = (FF_MAX_LFN + 1) * 2 + (FF_FS_EXFAT ? (FF_MAX_LFN + 44) / 15 * 32 : 0);
	// MAX_MALLOC in ff.c: the most dir_clear() asks for
	static constexpr size_t ClearBufSize = 0x8000;

	FatFsMemory() = default;
	FatFsMemory(const FatFsMemory &) = delete;
	FatFsMemory &operator=(const FatFsMemory &) = delete;

	void *alloc(size_t size) {
		if (size <= LfnBufSize && try_take(lfn_in_use))
			return lfn_buf;

		if (size <= ClearBufSize && try_take(clear_in_use)) {
			if (clear_buf)
				return clear_buf;

			// First use: allocated now, then kept
			clear_buf = std::malloc(ClearBufSize);
			if (clear_buf)
				return clear_buf;

			// No memory for it: give it back, and try malloc() for just this request
			release(clear_in_use);
		}

		return std::malloc(size);
	}

	void free(void *block) {
		if (!block)
			return;

		if (block == lfn_buf)
			release(lfn_in_use);
		else if (block == clear_buf)
			release(clear_in_use);
		else
			std::free(block);
	}

private:
	alignas(8) unsigned char lfn_buf[LfnBufSize]{};
	void *clear_buf = nullptr;
	std::atomic_flag lfn_in_use{};
	std::atomic_flag clear_in_use{};

	// True if the buffer was free and is now taken
	static bool try_take(std::atomic_flag &in_use) {
		return !in_use.test_and_set(std::memory_order_acquire);
	}

	static void release(std::atomic_flag &in_use) {
		in_use.clear(std::memory_order_release);
	}
};

} // namespace MetaModule
