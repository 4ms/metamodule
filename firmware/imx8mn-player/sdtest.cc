// SD card test for the 8MNANOLPD4-EVK's microSD slot.
// 1. The uSDHC driver (mdrivlib target/imx8mn_ca53/drivers/sdcard.hh) on its own: card info, the partition
//    table, read speed, and DMA vs bounce-buffer reads of the same blocks. Then writes: to 8MB of blocks
//    that no partition uses (after the last one), checking what reads back, then restoring what was there.
// 2. FatFS on top of it, through the firmware's SDCardOps (as the MetaModule mounts the SD card): lists the
//    first FAT partition's root directory, and reads its largest file (prints its CRC32, which U-Boot's
//    `crc32` command can check).
// 3. With SDTEST_WRITE: writes, reads back and deletes a file, 1:/sdtest.bin.

#include "conf/sdcard_conf.hh"
#include "drivers/sdcard.hh"
#include "ff.h"
#include "fs/fatfs/sdcard_ops.hh"
#include "platform.hh"
#include <cstdio>
#include <cstring>

using namespace MetaModule;

bool fatfs_register_disk(DiskOps *ops, uint8_t disk_id);

// FatFS timestamps
extern "C" DWORD get_fattime() {
	return ((2026 - 1980) << 25) | (11 << 21) | (30 << 16);
}

namespace
{

constexpr uint32_t CpuMHz = 1500;
constexpr uint32_t VddArm_mV = 1000;

constexpr uint32_t BufSize = 8 * 1024 * 1024;
alignas(64) uint8_t buf[BufSize];
alignas(64) uint8_t buf2[BufSize];
alignas(64) uint8_t saved[BufSize];

double seconds(uint64_t ticks) {
	return double(ticks) / double(Platform::ticks_per_sec());
}

double MBps(uint64_t bytes, uint64_t ticks) {
	return double(bytes) / (1024. * 1024.) / seconds(ticks);
}

uint32_t crc32(uint32_t crc, const uint8_t *data, size_t len) {
	static uint32_t table[256];
	if (table[1] == 0) {
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = i;
			for (int k = 0; k < 8; k++)
				c = (c & 1) ? (0xEDB88320 ^ (c >> 1)) : (c >> 1);
			table[i] = c;
		}
	}
	crc = ~crc;
	for (size_t i = 0; i < len; i++)
		crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	return ~crc;
}

uint32_t le32(const uint8_t *p) {
	return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
}

using SDCard = mdrivlib::SDCard<SDCardConf>;

void print_card_info(SDCard &sd) {
	auto &info = sd.info;
	auto MB = uint64_t(info.num_blocks) * 512 / (1024 * 1024);
	printf("Card: %s, %llu MB (%u blocks), %s\n",
		   info.high_capacity ? "SDHC/SDXC" : (info.v2 ? "SDSC v2" : "SDSC v1"),
		   (unsigned long long)MB,
		   unsigned(info.num_blocks),
		   info.high_speed ? "high speed" : "default speed");
	printf("Bus: 4-bit, %u kHz\n", unsigned(info.bus_clock_hz / 1000));

	// CID: manufacturer ID [127:120], OEM [119:104], product name [103:64]
	auto &cid = info.cid;
	char oem[3] = {char(cid[3] >> 16), char(cid[3] >> 8), 0};
	char name[6] = {char(cid[3]), char(cid[2] >> 24), char(cid[2] >> 16), char(cid[2] >> 8), char(cid[2]), 0};
	printf("CID: manufacturer 0x%02x, OEM '%s', product '%s'\n", unsigned(cid[3] >> 24), oem, name);
}

// Returns the last block that a partition uses, or 0 if unknown
uint32_t print_partitions(SDCard &sd) {
	if (!sd.read({buf, 512}, 0)) {
		printf("Read of block 0 failed (%s)\n", sd.last_error);
		return 0;
	}
	if (buf[510] != 0x55 || buf[511] != 0xAA) {
		printf("Block 0: no MBR signature (%02x %02x)\n", buf[510], buf[511]);
		return 0;
	}
	if (buf[446 + 4] == 0xEE) {
		// Protective MBR: the partitions are in the GPT (header in block 1)
		if (!sd.read({buf, 512}, 1) || std::memcmp(buf, "EFI PART", 8) != 0) {
			printf("Protective MBR, but no GPT header in block 1\n");
			return 0;
		}
		uint32_t last_used = 0;
		auto entries_lba = le32(buf + 72);
		auto num_entries = le32(buf + 80);
		auto entry_size = le32(buf + 84);
		printf("GPT partitions:\n");
		for (uint32_t i = 0; i < std::min(num_entries, 8u); i++) {
			auto off = i * entry_size;
			if (!sd.read({buf2, 512}, entries_lba + off / 512))
				return 0;
			auto e = buf2 + off % 512;
			auto first = le32(e + 32);
			auto last = le32(e + 40);
			if (first == 0)
				continue;
			last_used = std::max(last_used, last);
			char name[37] = {};
			for (int c = 0; c < 36; c++)
				name[c] = char(e[56 + c * 2]);
			printf("  %u: \"%s\", blocks %u - %u (%u MB)\n",
				   unsigned(i + 1),
				   name,
				   unsigned(first),
				   unsigned(last),
				   unsigned(uint64_t(last - first + 1) * 512 / (1024 * 1024)));
		}
		return last_used;
	}

	printf("MBR partitions:\n");
	uint32_t last_used = 0;
	for (int i = 0; i < 4; i++) {
		auto p = &buf[446 + i * 16];
		if (p[4] == 0)
			continue;
		auto start = le32(p + 8);
		auto count = le32(p + 12);
		printf("  %d: type 0x%02x, blocks %u - %u (%u MB)\n",
			   i + 1,
			   p[4],
			   unsigned(start),
			   unsigned(start + count - 1),
			   unsigned(uint64_t(count) * 512 / (1024 * 1024)));
		last_used = std::max(last_used, start + count - 1);
	}
	return last_used;
}

// Reads bytes from block 0 in chunks of chunk_bytes into dst. Returns ticks, or 0 if a read failed.
uint64_t timed_read(SDCard &sd, uint8_t *dst, uint32_t bytes, uint32_t chunk_bytes) {
	auto t0 = Platform::ticks();
	for (uint32_t off = 0; off < bytes; off += chunk_bytes) {
		if (!sd.read({dst + off, chunk_bytes}, off / 512)) {
			printf("Read failed at block %u (%s)\n", unsigned(off / 512), sd.last_error);
			return 0;
		}
	}
	return Platform::ticks() - t0;
}

void fill_pattern(uint8_t *dst, uint32_t bytes, uint32_t seed) {
	for (uint32_t i = 0; i < bytes; i += 4) {
		uint32_t v = (i + seed) * 2654435761u;
		std::memcpy(dst + i, &v, std::min(4u, bytes - i));
	}
}

// Writes in chunks of chunk_bytes from src to blocks starting at start_block. Returns ticks, or 0 if failed.
uint64_t timed_write(SDCard &sd, const uint8_t *src, uint32_t start_block, uint32_t bytes, uint32_t chunk_bytes) {
	auto t0 = Platform::ticks();
	for (uint32_t off = 0; off < bytes; off += chunk_bytes) {
		if (!sd.write({src + off, chunk_bytes}, start_block + off / 512)) {
			printf("  Write failed at block %u (%s)\n", unsigned(start_block + off / 512), sd.last_error);
			return 0;
		}
	}
	return Platform::ticks() - t0;
}

bool read_back_matches(SDCard &sd, const uint8_t *expected, uint32_t start_block, uint32_t bytes) {
	if (!sd.read({buf, bytes}, start_block)) {
		printf("  Read back failed (%s)\n", sd.last_error);
		return false;
	}
	return std::memcmp(buf, expected, bytes) == 0;
}

// Writes to blocks that no partition uses (after the last partition, before the backup GPT in the last 33
// blocks), checks what reads back, then writes back what was there.
void raw_write_test(SDCard &sd, uint32_t last_used_block) {
	constexpr uint32_t Bytes = BufSize;
	constexpr uint32_t Blocks = Bytes / 512;
	const uint32_t end_free = sd.info.num_blocks - 34;
	// 64MB after the last partition, 1MB-aligned
	const uint32_t start = (last_used_block + 1 + 131072 + 2047) & ~2047u;
	if (last_used_block == 0 || start + Blocks > end_free) {
		printf("\nNo unused blocks for the write test\n");
		return;
	}
	printf("\nWrite test on blocks %u - %u (in no partition):\n", unsigned(start), unsigned(start + Blocks - 1));

	if (!sd.read({saved, Bytes}, start)) {
		printf("  Saving them failed (%s)\n", sd.last_error);
		return;
	}

	// Large writes
	fill_pattern(buf2, Bytes, 1);
	if (auto t = timed_write(sd, buf2, start, Bytes, 1024 * 1024)) {
		bool ok = read_back_matches(sd, buf2, start, Bytes);
		printf("  %u kB in 1MB writes: %.1f MB/s, reads back %s\n",
			   unsigned(Bytes / 1024),
			   MBps(Bytes, t),
			   ok ? "OK" : "DIFFERENT");
	}

	// 4kB and single-block writes
	for (uint32_t chunk : {4096u, 512u}) {
		constexpr uint32_t SmallBytes = 256 * 1024;
		fill_pattern(buf2, SmallBytes, chunk);
		if (auto t = timed_write(sd, buf2, start, SmallBytes, chunk)) {
			bool ok = read_back_matches(sd, buf2, start, SmallBytes);
			printf("  %u kB in %u-byte writes: %.2f MB/s, reads back %s\n",
				   unsigned(SmallBytes / 1024),
				   unsigned(chunk),
				   MBps(SmallBytes, t),
				   ok ? "OK" : "DIFFERENT");
		}
	}

	// From an unaligned buffer (the bounce buffer), and a size that's not whole blocks (padded with zeros)
	{
		constexpr uint32_t OddBytes = 64 * 1024 + 1000;
		fill_pattern(buf2 + 4, OddBytes + 512, 7);
		if (timed_write(sd, buf2 + 4, start, OddBytes, OddBytes)) {
			bool ok = sd.read({buf, OddBytes + 512}, start) && std::memcmp(buf, buf2 + 4, OddBytes) == 0;
			for (uint32_t i = OddBytes; i < (OddBytes + 511) / 512 * 512; i++)
				ok = ok && buf[i] == 0;
			printf("  %u bytes from an unaligned buffer: reads back %s\n", unsigned(OddBytes), ok ? "OK" : "DIFFERENT");
		}
	}

	// Put back what was there
	if (timed_write(sd, saved, start, Bytes, 1024 * 1024)) {
		bool ok = read_back_matches(sd, saved, start, Bytes);
		printf("  Restored the original contents: %s\n", ok ? "OK" : "DIFFERENT");
	}
}

void raw_tests() {
	printf("\n--- uSDHC driver ---\n");

	auto t0 = Platform::ticks();
	SDCard sd;
	auto init_ticks = Platform::ticks() - t0;

	if (!sd.detect_card()) {
		printf("No card (%s)\n", sd.last_error[0] ? sd.last_error : "card detect says none");
		return;
	}
	printf("Initialized in %.1f ms\n", seconds(init_ticks) * 1000);
	print_card_info(sd);
	auto last_used_block = print_partitions(sd);

	// Sequential reads from block 0, in chunks of various sizes
	constexpr uint32_t TestBytes = BufSize;
	for (uint32_t chunk : {512u, 4096u, 65536u, 1024u * 1024u}) {
		auto bytes = (chunk == 512) ? TestBytes / 8 : TestBytes;
		if (auto t = timed_read(sd, buf, bytes, chunk))
			printf("Read %u kB in %u-byte reads: %.1f MB/s\n", unsigned(bytes / 1024), unsigned(chunk), MBps(bytes, t));
	}

	// The same blocks again, into an unaligned buffer (through the bounce buffer): must match
	std::memset(buf2, 0xA5, BufSize);
	constexpr uint32_t CmpBytes = 1024 * 1024;
	auto t = timed_read(sd, buf2 + 4, CmpBytes, CmpBytes);
	if (t) {
		bool same = std::memcmp(buf, buf2 + 4, CmpBytes) == 0;
		printf("Read %u kB into an unaligned buffer: %.1f MB/s, %s\n",
			   unsigned(CmpBytes / 1024),
			   MBps(CmpBytes, t),
			   same ? "matches" : "DIFFERENT");
	}

	// And one block at a time, compared with the 1MB reads
	std::memset(buf2, 0x5A, CmpBytes);
	if (timed_read(sd, buf2, CmpBytes, 512)) {
		bool same = std::memcmp(buf, buf2, CmpBytes) == 0;
		printf("Single-block reads of the same 1MB: %s\n", same ? "match" : "DIFFERENT");
	}
	printf("CRC32 of the first %u MB: %08x\n", unsigned(TestBytes / (1024 * 1024)), unsigned(crc32(0, buf, TestBytes)));

	raw_write_test(sd, last_used_block);
}

const char *fresult_str(FRESULT r) {
	static const char *const names[] = {
		"OK",			  "DISK_ERR",	 "INT_ERR",		   "NOT_READY",	   "NO_FILE",		"NO_PATH",
		"INVALID_NAME",	  "DENIED",		 "EXIST",		   "INVALID_OBJECT", "WRITE_PROTECTED", "INVALID_DRIVE",
		"NOT_ENABLED",	  "NO_FILESYSTEM", "MKFS_ABORTED",	   "TIMEOUT",	   "LOCKED",		"NOT_ENOUGH_CORE",
		"TOO_MANY_OPEN_FILES", "INVALID_PARAMETER"};
	return (unsigned(r) < sizeof(names) / sizeof(names[0])) ? names[r] : "?";
}

// Reads a whole file in chunks of chunk_bytes, into buf (wrapping around). Returns the CRC32.
bool read_file(const char *path, uint32_t chunk_bytes, uint32_t buf_offset, uint32_t *crc_out, uint64_t *ticks_out) {
	FIL f;
	auto res = f_open(&f, path, FA_READ);
	if (res != FR_OK) {
		printf("f_open %s: %s\n", path, fresult_str(res));
		return false;
	}
	uint32_t crc = 0;
	auto t0 = Platform::ticks();
	while (true) {
		UINT got = 0;
		res = f_read(&f, buf + buf_offset, chunk_bytes, &got);
		if (res != FR_OK) {
			printf("f_read: %s\n", fresult_str(res));
			f_close(&f);
			return false;
		}
		crc = crc32(crc, buf + buf_offset, got);
		if (got < chunk_bytes)
			break;
	}
	*ticks_out = Platform::ticks() - t0;
	*crc_out = crc;
	f_close(&f);
	return true;
}

#ifdef SDTEST_WRITE
void write_test() {
	constexpr const char *path = "1:/sdtest.bin";
	constexpr uint32_t Bytes = BufSize;

	for (uint32_t i = 0; i < Bytes; i += 4) {
		uint32_t v = i * 2654435761u;
		std::memcpy(&buf2[i], &v, 4);
	}
	auto expected_crc = crc32(0, buf2, Bytes);

	FIL f;
	auto res = f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS);
	if (res != FR_OK) {
		printf("f_open %s for writing: %s\n", path, fresult_str(res));
		return;
	}
	auto t0 = Platform::ticks();
	constexpr uint32_t Chunk = 1024 * 1024;
	for (uint32_t off = 0; off < Bytes; off += Chunk) {
		UINT written = 0;
		res = f_write(&f, buf2 + off, Chunk, &written);
		if (res != FR_OK || written != Chunk) {
			printf("f_write: %s (%u bytes)\n", fresult_str(res), unsigned(written));
			f_close(&f);
			return;
		}
	}
	res = f_close(&f);
	auto t = Platform::ticks() - t0;
	printf("Wrote %s, %u kB in 1MB writes: %.1f MB/s (%s)\n",
		   path,
		   unsigned(Bytes / 1024),
		   MBps(Bytes, t),
		   fresult_str(res));

	// Small unaligned writes over the start of it, then read it all back
	res = f_open(&f, path, FA_WRITE | FA_READ);
	if (res == FR_OK) {
		for (uint32_t off = 3; off < 64 * 1024; off += 1000) {
			UINT written = 0;
			f_lseek(&f, off);
			f_write(&f, buf2 + off, 7, &written);
		}
		f_close(&f);
	}

	uint32_t crc = 0;
	uint64_t ticks = 0;
	if (read_file(path, 1024 * 1024, 0, &crc, &ticks))
		printf("Read back: CRC32 %08x, %s\n", unsigned(crc), crc == expected_crc ? "matches" : "DIFFERENT");

	res = f_unlink(path);
	printf("Deleted %s: %s\n", path, fresult_str(res));
}
#endif

void fatfs_tests() {
	printf("\n--- FatFS (SDCardOps) ---\n");

	static SDCardOps<SDCardConf> ops;
	fatfs_register_disk(&ops, 1);

	static FATFS fs;
	auto res = f_mount(&fs, "1:", 1);
	if (res != FR_OK) {
		printf("f_mount: %s\n", fresult_str(res));
		return;
	}

	char label[24]{};
	f_getlabel("1:", label, nullptr);
	DWORD free_clusters = 0;
	FATFS *pfs = nullptr;
	f_getfree("1:", &free_clusters, &pfs);
	auto cluster_bytes = uint64_t(fs.csize) * 512;
	printf("Mounted 1: (FAT type %u, %u-byte clusters, label '%s'), %llu MB of %llu MB free\n",
		   unsigned(fs.fs_type),
		   unsigned(cluster_bytes),
		   label,
		   (unsigned long long)(free_clusters * cluster_bytes / (1024 * 1024)),
		   (unsigned long long)((fs.n_fatent - 2) * cluster_bytes / (1024 * 1024)));

	DIR dir;
	FILINFO fno;
	char biggest[FF_MAX_LFN + 4] = {};
	FSIZE_t biggest_size = 0;
	res = f_opendir(&dir, "1:/");
	if (res != FR_OK) {
		printf("f_opendir: %s\n", fresult_str(res));
		return;
	}
	printf("1:/\n");
	while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0]) {
		bool is_dir = fno.fattrib & AM_DIR;
		printf("  %-32s %10llu%s\n", fno.fname, (unsigned long long)fno.fsize, is_dir ? " <dir>" : "");
		if (!is_dir && fno.fsize > biggest_size) {
			biggest_size = fno.fsize;
			snprintf(biggest, sizeof biggest, "1:/%s", fno.fname);
		}
	}
	f_closedir(&dir);

	if (biggest_size) {
		uint32_t crc = 0;
		uint64_t ticks = 0;
		if (read_file(biggest, 1024 * 1024, 0, &crc, &ticks)) {
			printf("Read %s (%llu bytes) in 1MB reads: %.1f MB/s, CRC32 %08x\n",
				   biggest,
				   (unsigned long long)biggest_size,
				   MBps(biggest_size, ticks),
				   unsigned(crc));
		}
		uint32_t crc2 = 0;
		if (read_file(biggest, 4000, 4, &crc2, &ticks)) {
			printf("Again in 4000-byte reads into an unaligned buffer: %.1f MB/s, CRC32 %s\n",
				   MBps(biggest_size, ticks),
				   crc2 == crc ? "matches" : "DIFFERENT");
		}
	}

#ifdef SDTEST_WRITE
	write_test();
#endif

	f_unmount("1:");
}

} // namespace

int main() {
	setvbuf(stdout, nullptr, _IONBF, 0);

	auto mhz = Platform::set_cpu_clock(CpuMHz, VddArm_mV);
	printf("A53 clock: %u MHz. SD card test%s\n", unsigned(mhz),
#ifdef SDTEST_WRITE
		   " (with write test)"
#else
		   " (read-only)"
#endif
	);

	raw_tests();
	fatfs_tests();

	printf("\nDone.\n");
	while (true)
		asm volatile("wfi");
}
