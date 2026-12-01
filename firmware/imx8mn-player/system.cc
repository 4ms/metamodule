// C/C++ runtime support for the player on the four A53 cores: console, heap, newlib's locks, and the
// per-core state that newlib and libsupc++ keep in globals (errno, the C++ exception globals).
//
// Same roles as MP2's system/sbrk_ca35.cc, lock_aarch64.cc and reent_ca35.cc, simplified: here each core
// has one process (its main loop: the player takes no locks in interrupts), so a lock is owned by a core.
#include "fsl_device_registers.h"
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <sys/lock.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/times.h>

namespace
{
constexpr unsigned NumCores = 4;

unsigned core() {
	uint64_t mpidr;
	asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
	return mpidr & 0x3;
}
} // namespace

//
// Console: UART2, set up by U-Boot (115200 8N1)
//
extern "C" void putchar_s(const char c) {
	while (UART2->UTS & UART_UTS_TXFULL_MASK)
		;
	UART2->UTXD = (uint8_t)c;
}

extern "C" void early_puts(const char *s) {
	while (*s) {
		if (*s == '\n')
			putchar_s('\r');
		putchar_s(*s++);
	}
}

extern "C" void early_puthex64(uint64_t v) {
	const char hex[] = "0123456789abcdef";
	putchar_s('0');
	putchar_s('x');
	for (int shift = 60; shift >= 0; shift -= 4)
		putchar_s(hex[(v >> shift) & 0xF]);
}

extern "C" void early_print_el() {
	early_puts("\n\nimx8mn-player\n");
}

// stdout is unbuffered (main() sets it), so each printf comes here a piece at a time. newlib locks the
// FILE... except that FILE locks are no-ops (see below), so lines from different cores could interleave:
// the player only prints from core 0 while the others run.
extern "C" int _write(int, const char *ptr, int len) {
	for (int i = 0; i < len; i++) {
		if (ptr[i] == '\n')
			putchar_s('\r');
		putchar_s(ptr[i]);
	}
	return len;
}

extern "C" int _read(int, char *, int) {
	return 0;
}
extern "C" int _close(int) {
	return -1;
}
extern "C" int _fstat(int, struct stat *st) {
	st->st_mode = S_IFCHR;
	return 0;
}
extern "C" int _isatty(int) {
	return 1;
}
extern "C" int _lseek(int, int, int) {
	return 0;
}
extern "C" int _open(const char *, int, ...) {
	errno = ENOENT;
	return -1;
}
extern "C" int _unlink(const char *) {
	errno = ENOENT;
	return -1;
}
extern "C" int _link(const char *, const char *) {
	errno = ENOENT;
	return -1;
}
extern "C" int _stat(const char *, struct stat *) {
	errno = ENOENT;
	return -1;
}
extern "C" int mkdir(const char *, mode_t) {
	errno = ENOENT;
	return -1;
}
extern "C" void _exit(int) {
	early_puts("_exit\n");
	while (true)
		asm volatile("wfi");
}
extern "C" int _kill(int, int) {
	return -1;
}
extern "C" int _getpid() {
	return 1;
}

// We link without crti.o/crtbegin.o (-nostartfiles)
extern "C" void _init() {
}
extern "C" void _fini() {
}
extern "C" {
void *__dso_handle = &__dso_handle;
}

//
// Time: the generic timer
//
static uint64_t cntpct() {
	uint64_t v;
	asm volatile("isb; mrs %0, cntpct_el0" : "=r"(v));
	return v;
}
static uint64_t cntfrq() {
	uint64_t v;
	asm volatile("mrs %0, cntfrq_el0" : "=r"(v));
	return v;
}

extern "C" int _gettimeofday(struct timeval *tv, void *) {
	if (tv) {
		auto t = cntpct();
		auto f = cntfrq();
		tv->tv_sec = t / f;
		tv->tv_usec = (t % f) * 1'000'000 / f;
	}
	return 0;
}

extern "C" clock_t _times(struct tms *) {
	return cntpct() / (cntfrq() / 1000);
}

extern "C" uint32_t HAL_GetTick(); // mdrivlib: drivers/hal_cnt.cc

// No filesystem: directory listing always fails (the Rack adaptor's system::getEntries() uses it)
extern "C" void *opendir(const char *) {
	errno = ENOENT;
	return nullptr;
}
extern "C" void *readdir(void *) {
	return nullptr;
}
extern "C" int closedir(void *) {
	return 0;
}
// The rest of dirent.h, which plugins can import (the firmware's src/fs/dirent/dirent.cc doesn't do these either)
extern "C" int alphasort(const void *, const void *) {
	return -1;
}
extern "C" int dirfd(void *) {
	return -1;
}
extern "C" void *fdopendir(int) {
	return nullptr;
}
extern "C" int readdir_r(void *, void *, void **result) {
	if (result)
		*result = nullptr;
	return ENOENT;
}
extern "C" void rewinddir(void *) {
}
extern "C" int scandir(const char *, void *, void *, void *) {
	errno = ENOENT;
	return -1;
}
extern "C" void seekdir(void *, long) {
}
extern "C" long telldir(void *) {
	return -1;
}

//
// Heap: from the end of the image to the end of the RAM region (linker.ld)
//
extern char _heap_start;
extern char _heap_end;

extern "C" void *_sbrk(ptrdiff_t incr) {
	static char *brk = &_heap_start;
	if (incr > (&_heap_end - brk) || incr < (&_heap_start - brk)) {
		errno = ENOMEM;
		return reinterpret_cast<void *>(-1);
	}
	char *prev = brk;
	brk += incr;
	return prev;
}

size_t heap_region_size() {
	return size_t(&_heap_end - &_heap_start);
}

//
// newlib's locks (retargetable locking): recursive spinlocks owned by a core.
// Defining these replaces the toolchain's do-nothing versions.
//
extern "C" {
struct __lock {
	std::atomic<uint32_t> owner; // 0 = free, else core + 1
	uint32_t count;
};

struct __lock __lock___malloc_recursive_mutex{};
struct __lock __lock___atexit_recursive_mutex{};
struct __lock __lock___env_recursive_mutex{};
struct __lock __lock___tz_mutex{};
struct __lock __lock___at_quick_exit_mutex{};
struct __lock __lock___dd_hash_mutex{};
struct __lock __lock___arc4random_mutex{};
struct __lock __lock___sfp_recursive_mutex{};

static bool try_acquire(_LOCK_T lock) {
	uint32_t me = core() + 1;
	if (lock->owner.load(std::memory_order_relaxed) == me) {
		lock->count++;
		return true;
	}
	uint32_t expected = 0;
	if (lock->owner.compare_exchange_strong(expected, me, std::memory_order_acquire, std::memory_order_relaxed)) {
		lock->count = 1;
		return true;
	}
	return false;
}

static void release(_LOCK_T lock) {
	if (!lock || lock->owner.load(std::memory_order_relaxed) != core() + 1)
		return;
	if (--lock->count == 0)
		lock->owner.store(0, std::memory_order_release);
}

// FILE locks: newlib asks for one per FILE. As on MP1/MP2 there are none: a null lock is ignored.
// (A FILE that fopen() allocates isn't zeroed, so this must set it.)
void __retarget_lock_init_recursive(_LOCK_T *lock) {
	if (lock)
		*lock = nullptr;
}
void __retarget_lock_init(_LOCK_T *lock) {
	if (lock)
		*lock = nullptr;
}
void __retarget_lock_close_recursive(_LOCK_T) {
}
void __retarget_lock_close(_LOCK_T) {
}

void __retarget_lock_acquire_recursive(_LOCK_T lock) {
	if (lock)
		while (!try_acquire(lock))
			;
}
void __retarget_lock_acquire(_LOCK_T lock) {
	__retarget_lock_acquire_recursive(lock);
}
int __retarget_lock_try_acquire_recursive(_LOCK_T lock) {
	return lock ? try_acquire(lock) : 0;
}
int __retarget_lock_try_acquire(_LOCK_T lock) {
	return __retarget_lock_try_acquire_recursive(lock);
}
void __retarget_lock_release_recursive(_LOCK_T lock) {
	release(lock);
}
void __retarget_lock_release(_LOCK_T lock) {
	release(lock);
}
}

//
// Per-core errno and C++ exception globals (the toolchain's are single, shared by all cores)
//
namespace
{
std::array<int, NumCores> errnos{};
}

extern "C" int *__errno() {
	return &errnos[core()];
}

namespace __cxxabiv1
{
struct __cxa_exception;

struct __cxa_eh_globals {
	__cxa_exception *caughtExceptions;
	unsigned int uncaughtExceptions;
};

namespace
{
std::array<__cxa_eh_globals, NumCores> eh_globals{};
}

extern "C" __cxa_eh_globals *__cxa_get_globals_fast() noexcept {
	return &eh_globals[core()];
}

extern "C" __cxa_eh_globals *__cxa_get_globals() noexcept {
	return &eh_globals[core()];
}
} // namespace __cxxabiv1

//
// MetaModule's system API (hardware_support/ in the firmware)
//
namespace MetaModule::System
{
uint32_t total_memory() {
	return uint32_t(heap_region_size());
}

uint32_t free_memory() {
	struct mallinfo mi = mallinfo();
	return total_memory() - mi.uordblks;
}

bool hardware_random_ready() {
	return true;
}

uint32_t hardware_random() {
	return std::rand();
}

uint32_t random() {
	return std::rand();
}

uint32_t get_ticks() {
	return HAL_GetTick();
}

void delay_ms(uint32_t ms) {
	auto start = HAL_GetTick();
	while (HAL_GetTick() - start < ms)
		;
}
} // namespace MetaModule::System
