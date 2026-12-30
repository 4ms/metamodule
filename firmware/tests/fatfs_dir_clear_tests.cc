#include "doctest.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <vector>

extern "C" {
#include "diskio.h"
#include "ff.h"
}
#include "ff_memory.hh"

// FatFS (lib/fatfs/source/ff.c with src/fs/fatfs/ffconf.h) on a disk image in RAM, to check how f_mkdir()
// clears a new directory's cluster.
//
// This file defines the FatFS port (disk_*, get_fattime, VolToPart, ff_memalloc/free) for the whole
// test binary, so no other test can link src/fs/fatfs/diskio.cc or fattime.cc.

namespace
{

constexpr unsigned SectorSize = 512;
constexpr BYTE TestDrive = 1; // "sdc:"

struct RamImage {
	std::vector<uint8_t> data;
	// Fails every write of only zeros to the data area, that is, clearing a cluster (with single- or
	// multi-sector writes alike)
	bool fail_clearing = false;
	LBA_t data_start = 0;
	unsigned writes = 0;
	unsigned largest_write = 0;
};

RamImage image;

// The port's memory, as in src/fs/fatfs/diskio.cc. FatFS asks for the LFN working buffer always with the same size,
// so every other request is dir_clear()'s. Those can fail above a size.
MetaModule::FatFsMemory memory;
UINT alloc_limit = 0xFFFFFFFF;
unsigned clear_allocs = 0;
std::set<UINT> sizes;
std::set<void *> outstanding;
// Set in ff_memalloc/ff_memfree and checked after the FatFS call, because a doctest macro could throw through ff.c
bool bad_block = false;

bool is_lfn_request(UINT msize) {
	return msize == MetaModule::FatFsMemory::LfnBufSize;
}

void reset_counts() {
	image.writes = 0;
	image.largest_write = 0;
	clear_allocs = 0;
	sizes.clear();
}

} // namespace

extern "C" void *ff_memalloc(UINT msize) {
	if (!is_lfn_request(msize)) {
		if (msize > alloc_limit)
			return nullptr;
		clear_allocs++;
	}
	sizes.insert(msize);
	auto block = memory.alloc(msize);
	// Each block handed out once at a time
	if (block && !outstanding.insert(block).second)
		bad_block = true;
	return block;
}

extern "C" void ff_memfree(void *mblock) {
	if (outstanding.erase(mblock) != 1)
		bad_block = true;
	memory.free(mblock);
}

PARTITION VolToPart[FF_VOLUMES] = {{0, 0}, {TestDrive, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}};

extern "C" DSTATUS disk_status(BYTE pdrv) {
	return pdrv == TestDrive ? 0 : STA_NOINIT;
}

extern "C" DSTATUS disk_initialize(BYTE pdrv) {
	return disk_status(pdrv);
}

extern "C" DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count) {
	if (pdrv != TestDrive || (sector + count) * SectorSize > image.data.size())
		return RES_PARERR;
	std::memcpy(buff, image.data.data() + sector * SectorSize, count * SectorSize);
	return RES_OK;
}

extern "C" DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) {
	if (pdrv != TestDrive || (sector + count) * SectorSize > image.data.size())
		return RES_PARERR;
	if (image.fail_clearing && sector >= image.data_start &&
		std::all_of(buff, buff + count * SectorSize, [](BYTE b) { return b == 0; }))
		return RES_ERROR;
	image.writes++;
	image.largest_write = std::max(image.largest_write, (unsigned)count);
	std::memcpy(image.data.data() + sector * SectorSize, buff, count * SectorSize);
	return RES_OK;
}

extern "C" DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff) {
	if (pdrv != TestDrive)
		return RES_PARERR;
	switch (cmd) {
		case CTRL_SYNC:
			return RES_OK;
		case GET_SECTOR_COUNT:
			*(LBA_t *)buff = image.data.size() / SectorSize;
			return RES_OK;
		case GET_SECTOR_SIZE:
			*(WORD *)buff = SectorSize;
			return RES_OK;
		case GET_BLOCK_SIZE:
			*(DWORD *)buff = 1;
			return RES_OK;
	}
	return RES_PARERR;
}

extern "C" DWORD get_fattime() {
	return (DWORD)(46 << 25) | (1 << 21) | (1 << 16);
}

namespace
{

// Formats a fresh image whose data area is full of garbage, so a cluster that isn't cleared shows up
void format(BYTE fmt, DWORD cluster_bytes, size_t image_bytes) {
	image = {};
	alloc_limit = 0xFFFFFFFF;
	outstanding.clear();
	bad_block = false;
	image.data.assign(image_bytes, 0xA5);
	MKFS_PARM opt{fmt, 1, 0, 0, cluster_bytes};
	std::vector<BYTE> work(64 * 1024);
	REQUIRE(f_mkfs("sdc:", &opt, work.data(), work.size()) == FR_OK);
}

// Mounted for the scope, also when a REQUIRE ends the test early
struct Mounted {
	FATFS fs{};
	Mounted() {
		REQUIRE(f_mount(&fs, "sdc:", 1) == FR_OK);
	}
	~Mounted() {
		f_unmount("sdc:");
	}
};

DWORD free_clusters(FATFS &fs) {
	DWORD n = 0;
	FATFS *p = &fs;
	REQUIRE(f_getfree("sdc:", &n, &p) == FR_OK);
	return n;
}

// The new directory's whole first cluster, read back from the image
std::vector<uint8_t> dir_cluster(FATFS &fs, const char *path) {
	DIR dir{};
	REQUIRE(f_opendir(&dir, path) == FR_OK);
	auto first = fs.database + (LBA_t)(dir.obj.sclust - 2) * fs.csize;
	f_closedir(&dir);
	auto begin = image.data.begin() + first * SectorSize;
	return {begin, begin + fs.csize * SectorSize};
}

// Without the dot entries on FAT: nothing at all
bool cleared(FATFS &fs, const char *path) {
	auto cluster = dir_cluster(fs, path);
	const size_t dot_entries = fs.fs_type == FS_EXFAT ? 0 : 64;
	return std::all_of(cluster.begin() + dot_entries, cluster.end(), [](uint8_t b) { return b == 0; });
}

// -1 if the directory can't be read
int entries(const char *path) {
	DIR dir{};
	FILINFO fno{};
	if (f_opendir(&dir, path) != FR_OK)
		return -1;
	int n = 0;
	while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0])
		n++;
	f_closedir(&dir);
	return n;
}

bool write_file(const char *path) {
	FIL f{};
	UINT bw = 0;
	if (f_open(&f, path, FA_WRITE | FA_CREATE_NEW) != FR_OK)
		return false;
	bool ok = f_write(&f, "abc", 3, &bw) == FR_OK && bw == 3;
	return f_close(&f) == FR_OK && ok;
}

void check_mkdir_clears(BYTE fmt, DWORD cluster_bytes, size_t image_bytes) {
	format(fmt, cluster_bytes, image_bytes);
	Mounted m;
	REQUIRE(m.fs.csize == cluster_bytes / SectorSize);

	reset_counts();
	REQUIRE(f_mkdir("sdc:/new") == FR_OK);

	// Multi-sector writes of at most 64 sectors (32 KB), from one buffer that is freed again. A cluster of
	// one sector needs no buffer.
	CHECK(image.largest_write == std::min<unsigned>(m.fs.csize, 64));
	CHECK(clear_allocs == (m.fs.csize > 1 ? 1 : 0));
	CHECK(outstanding.empty());
	CHECK_FALSE(bad_block);

	// Nothing of the garbage is left, and files can go in it
	CHECK(cleared(m.fs, "sdc:/new"));
	CHECK(entries("sdc:/new") == 0);
	CHECK(write_file("sdc:/new/FILE.TXT"));
	CHECK(entries("sdc:/new") == 1);
}

} // namespace

TEST_CASE("fatfs: mkdir clears the new directory's cluster with multi-sector writes") {
	SUBCASE("FAT, 512 B clusters") {
		check_mkdir_clears(FM_FAT, 512, 4 * 1024 * 1024);
	}
	SUBCASE("FAT, 1 KB clusters") {
		check_mkdir_clears(FM_FAT, 1024, 4 * 1024 * 1024);
	}
	SUBCASE("FAT, 32 KB clusters") {
		check_mkdir_clears(FM_FAT, 32 * 1024, 16 * 1024 * 1024);
	}
	SUBCASE("exFAT, 128 KB clusters") {
		check_mkdir_clears(FM_EXFAT, 128 * 1024, 64 * 1024 * 1024);
	}
}

TEST_CASE("fatfs: mkdir uses a smaller buffer, or none, if memory is short") {
	format(FM_EXFAT, 128 * 1024, 64 * 1024 * 1024);
	Mounted m;

	SUBCASE("8 KB") {
		alloc_limit = 8 * 1024;
		reset_counts();
		CHECK(f_mkdir("sdc:/new") == FR_OK);
		CHECK(image.largest_write == 16);
		CHECK(clear_allocs == 1);
	}
	SUBCASE("none") {
		alloc_limit = 0;
		reset_counts();
		CHECK(f_mkdir("sdc:/new") == FR_OK);
		CHECK(image.largest_write == 1);
		CHECK(image.writes > m.fs.csize);
		CHECK(clear_allocs == 0);
	}

	CHECK(outstanding.empty());
	CHECK(cleared(m.fs, "sdc:/new"));
	CHECK(entries("sdc:/new") == 0);
}

TEST_CASE("fatfs: a directory that grows past its first cluster gets the next one cleared too") {
	// 2 KB clusters hold 64 entries, so 70 files need a second cluster (dir_next() clears it)
	format(FM_FAT, 2 * 1024, 4 * 1024 * 1024);
	Mounted m;
	REQUIRE(f_mkdir("sdc:/new") == FR_OK);

	reset_counts();
	for (int i = 0; i < 70; i++) {
		char path[32];
		std::snprintf(path, sizeof path, "sdc:/new/F%02d.TXT", i);
		REQUIRE(write_file(path));
	}
	CHECK(clear_allocs == 1);
	CHECK(outstanding.empty());
	CHECK_FALSE(bad_block);
	CHECK(image.largest_write == 4);
	CHECK(entries("sdc:/new") == 70);
}

TEST_CASE("fatfs: mkdir fails cleanly if clearing the cluster fails") {
	for (BYTE fmt : {BYTE(FM_FAT), BYTE(FM_EXFAT)}) {
		CAPTURE(fmt);
		format(fmt, fmt == FM_EXFAT ? 128 * 1024 : 32 * 1024, fmt == FM_EXFAT ? 64 * 1024 * 1024 : 16 * 1024 * 1024);
		DWORD free_before = 0;
		{
			Mounted m;
			free_before = free_clusters(m.fs);

			image.data_start = m.fs.database;
			image.fail_clearing = true;
			reset_counts();
			CHECK(f_mkdir("sdc:/new") == FR_DISK_ERR);
			image.fail_clearing = false;
			CHECK(outstanding.empty()); // freed also when the write fails
			CHECK_FALSE(bad_block);

			// The directory isn't there and the next try works
			FILINFO fno{};
			CHECK(f_stat("sdc:/new", &fno) == FR_NO_FILE);
			CHECK(f_mkdir("sdc:/new") == FR_OK);
		}

		// Counted again from the disk: on FAT only the second directory's cluster is in use, so the failed
		// one went back (FatFS frees it in its sector buffer, which the next operation writes). On exFAT
		// FatFS can leave the failed directory's cluster marked in the bitmap (it does so also without the
		// multi-sector clearing), so that one isn't checked there.
		Mounted m;
		if (fmt == FM_EXFAT)
			CHECK(free_clusters(m.fs) >= free_before - 2);
		else
			CHECK(free_clusters(m.fs) == free_before - 1);
		CHECK(entries("sdc:/new") == 0);
	}
}

TEST_CASE("fatfs: every request for the LFN working buffer has the size the port keeps a buffer for") {
	format(FM_EXFAT, 128 * 1024, 64 * 1024 * 1024);
	Mounted m;
	reset_counts();

	CHECK(write_file("sdc:/A file with a long name.txt"));
	CHECK(entries("sdc:/") == 1);
	// No directory is cleared here, so FatFS asks only for the LFN buffer
	CHECK(sizes == std::set<UINT>{MetaModule::FatFsMemory::LfnBufSize});
	CHECK(outstanding.empty());
	CHECK_FALSE(bad_block);
}

TEST_CASE("fatfs: the port's memory reuses its two buffers, and falls back to malloc") {
	using MetaModule::FatFsMemory;
	// Static like the port's, because it keeps its dir_clear() buffer for good. Every subcase gives back what it
	// takes.
	static FatFsMemory mem;

	SUBCASE("The LFN buffer and the dir_clear() buffer are the same blocks every time") {
		auto lfn = mem.alloc(FatFsMemory::LfnBufSize);
		auto clear = mem.alloc(FatFsMemory::ClearBufSize);
		REQUIRE(lfn);
		REQUIRE(clear);
		CHECK(lfn != clear);
		mem.free(clear);
		mem.free(lfn);

		CHECK(mem.alloc(FatFsMemory::LfnBufSize) == lfn);
		CHECK(mem.alloc(4096) == clear);
		mem.free(clear);
		mem.free(lfn);

		// Any size that fits, in either
		CHECK(mem.alloc(512) == lfn);
		CHECK(mem.alloc(1024) == clear);
		mem.free(lfn);
		mem.free(clear);
	}

	SUBCASE("A request while its buffer is in use gets the other one, or malloc") {
		auto lfn = mem.alloc(FatFsMemory::LfnBufSize);
		auto clear = mem.alloc(FatFsMemory::LfnBufSize);
		auto other = mem.alloc(FatFsMemory::LfnBufSize);
		auto big = mem.alloc(16 * 1024);
		REQUIRE(lfn);
		REQUIRE(clear);
		REQUIRE(other);
		REQUIRE(big);
		CHECK(std::set<void *>{lfn, clear, other, big}.size() == 4);

		// Usable to the full size
		std::memset(other, 0x5a, FatFsMemory::LfnBufSize);
		std::memset(big, 0x5a, 16 * 1024);
		mem.free(other);
		mem.free(big);
		mem.free(clear);
		mem.free(lfn);

		CHECK(mem.alloc(FatFsMemory::LfnBufSize) == lfn);
		CHECK(mem.alloc(FatFsMemory::LfnBufSize) == clear);
		mem.free(lfn);
		mem.free(clear);
	}

	SUBCASE("More than the dir_clear() buffer gets malloc") {
		auto clear = mem.alloc(FatFsMemory::ClearBufSize);
		mem.free(clear);
		auto big = mem.alloc(FatFsMemory::ClearBufSize + 1);
		REQUIRE(big);
		CHECK(big != clear);
		std::memset(big, 0x5a, FatFsMemory::ClearBufSize + 1);
		mem.free(big);
		CHECK(mem.alloc(FatFsMemory::ClearBufSize) == clear);
		mem.free(clear);
	}

	SUBCASE("Freeing a null pointer does nothing") {
		mem.free(nullptr);
		auto lfn = mem.alloc(FatFsMemory::LfnBufSize);
		CHECK(lfn);
		mem.free(lfn);
	}
}
