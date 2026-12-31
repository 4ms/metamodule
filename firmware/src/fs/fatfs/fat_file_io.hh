#pragma once
#include "disk_ops.hh"
#include "fs/dir_entry_kind.hh"
#include "fs/fatfs/delete_node.hh"
#include "fs/volumes.hh"
#include "pr_dbg.hh"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// defined in fatfs/diskio.cc:
bool fatfs_register_disk(DiskOps *ops, uint8_t disk_id);

class FatFileIO {
	using Volume = MetaModule::Volume;

	FATFS fs{};
	const Volume _vol;
	const char _fatvol[3];	//NOLINT
	const char _volname[8]; //NOLINT

public:
	struct __attribute__((packed)) FileInfo {
		uint32_t size;
		uint8_t year;
		uint8_t month;
		uint8_t day;
		uint8_t hour;
		uint8_t minute;
		uint8_t second;
	};

	FatFileIO(DiskOps *diskops, Volume vol_id)
		: _vol{vol_id}
		, _fatvol{char(char(vol_id) + '0'), ':', '\0'}
		, _volname{'F', 'A', 'T', 'F', 'S', ':', char(char(vol_id) + '0'), '\0'} {
		if (!fatfs_register_disk(diskops, static_cast<unsigned>(_vol))) {
			pr_err("Failed to register FAT FS Disk %d\n", _vol);
		}
	}

	bool mount_disk() {
		// Try mounting previously mounted partition,
		// if that fails, try auto-detect, then each partition 1 - 8.

		uint8_t err = 0;

		// Don't try auto-scan twice in a row
		uint8_t first_part_num = (VolToPart[(unsigned)_vol].pt == 0) ? 1 : 0;

		for (uint8_t part_num = first_part_num; part_num <= 9; part_num++) {

			if (err = f_mount(&fs, _fatvol, 1); err == FR_OK) {
				pr_trace("Mounted partition %d on volume %d\n", VolToPart[(unsigned)_vol].pt, _vol);
				return true;
			}

			pr_trace("Tried and failed to mount vol %d, part %d. err:%d\n", _vol, VolToPart[(unsigned)_vol].pt, err);

			VolToPart[(unsigned)_vol].pt = part_num;
		}

		if (VolToPart[(unsigned)_vol].pt == 9) {
			VolToPart[(unsigned)_vol].pt = 0;
		}

		pr_err("Could not mount volume %d, tried auto scanning and manually loading partitions 1-8. last err: %d\n",
			   _vol,
			   err);
		return false;
	}

	bool unmount_drive() {
		return f_unmount(_fatvol) == FR_OK;
	}

	bool unmount_disk() {
		auto disk_id = static_cast<uint8_t>(_vol);
		return (disk_ioctl(disk_id, CTRL_EJECT, nullptr) == RES_OK);
	}

	std::string_view volname() {
		return _volname;
	}

	Volume vol_id() {
		return _vol;
	}

	bool is_mounted() {
		auto disk_id = static_cast<uint8_t>(_vol);
		uint8_t mounted = 0;
		auto err = disk_ioctl(disk_id, MMC_GET_SDSTAT, &mounted);
		return (err == RES_OK) && mounted;
	}

	bool format_disk() {
		BYTE work[FF_MAX_SS * 2];
		MKFS_PARM opts{.fmt = FM_SFD | FM_ANY, .align = 512, .au_size = 512};
		auto res = f_mkfs(_fatvol, &opts, work, sizeof(work));
		if (res != FR_OK) {
			pr_err("Formatting failed with error code %d\n", res);
			return false;
		}

		res = f_mount(&fs, _fatvol, 1);
		if (res != FR_OK) {
			pr_err("Disk not mounted, err %d\n", res);
			return false;
		}

		return true;
	}

	// Some hosts mount by label (/Volumes/<label> on macOS).
	bool set_label(std::string_view label) {
		// f_setlabel takes "<drive>:<label>"
		std::string vol_label{_fatvol};
		vol_label += label;

		if (auto res = f_setlabel(vol_label.c_str()); res != FR_OK) {
			pr_err("Setting volume label failed with error code %d\n", res);
			return false;
		}
		return true;
	}

	void set_file_timestamp(std::string_view filename, uint32_t timestamp) {
		FILINFO fno;

		if (!get_fat_filinfo(filename, fno)) {
			pr_err("Could not read file %s\n", filename.data());
			return;
		}

		fno.fdate = timestamp >> 16;
		fno.ftime = timestamp & 0xFFFF;

		if (f_utime(filename.data(), &fno) != FR_OK)
			pr_err("Could not update timestamp of %s\n", filename.data());
	}

	uint32_t get_file_timestamp(std::string_view filename) {
		FILINFO fno;
		if (!get_fat_filinfo(filename, fno))
			return 0;

		return rawtimestamp(fno);
	}

	uint32_t rawtimestamp(FILINFO &fno) {
		return ((uint32_t)fno.fdate << 16) | (uint32_t)fno.ftime;
	}

	FileInfo get_file_info(std::string_view filename) {
		FILINFO fno;
		if (!get_fat_filinfo(filename, fno))
			return {.size = 0};

		return FileInfo{
			.size = static_cast<uint32_t>(fno.fsize),
			.year = static_cast<uint8_t>(fno.fdate >> 9),			 //top 7 bits are year-1980 1980..2107
			.month = static_cast<uint8_t>((fno.fdate >> 5) & 0x0F),	 //middle 4 bits are month 1..12
			.day = static_cast<uint8_t>(fno.fdate & 0x1F),			 //bottom 5 bits are day 1..31
			.hour = static_cast<uint8_t>(fno.ftime >> 11),			 //top 5 bits are hour 0..23
			.minute = static_cast<uint8_t>((fno.ftime >> 5) & 0x3F), //middle 6 bits are minute 0..59
			.second = static_cast<uint8_t>((fno.ftime & 0x1F) * 2)	 //bottom 5 bits are seconds/2 0..29
		};
	}

	bool file_exists(std::string_view filename) {
		auto res = f_stat(filename.data(), nullptr);
		return res == FR_OK;
	}

	bool get_fat_filinfo(std::string_view filename, FILINFO &fno) {
		f_chdrive(_fatvol);

		auto res = f_stat(filename.data(), &fno);
		if (res != FR_OK) {
			if (!mount_disk())
				return false;

			if (f_stat(filename.data(), &fno))
				return false;
		}
		return true;
	}

	uint32_t get_file_size(std::string_view filename) {
		return get_file_info(filename).size;
	}

	bool open(const std::string_view filename, FIL *out, uint8_t modes) {
		f_chdrive(_fatvol);

		if (f_open(out, filename.data(), modes) != FR_OK) {
			if (!mount_disk())
				return false;

			if (f_open(out, filename.data(), modes) != FR_OK)
				return false;
		}

		return true;
	}

	std::optional<uint32_t> read(FIL *fil, std::span<char> buffer) {
		UINT bytes_read = 0;
		if (f_read(fil, buffer.data(), buffer.size_bytes(), &bytes_read) != FR_OK) {
			f_close(fil);
			return std::nullopt;
		}

		return bytes_read;
	}

	void close(FIL *fil) {
		f_close(fil);
	}

	int seek(FIL *fil, int offset, int whenc) {
		FRESULT t{FR_INT_ERR};
		if (whenc == SEEK_SET) {
			t = f_lseek(fil, offset);
		} else if (whenc == SEEK_CUR) {
			t = f_lseek(fil, f_tell(fil) + offset);
		} else if (whenc == SEEK_END) {
			t = f_lseek(fil, f_size(fil) + offset);
		}

		if (t != FR_OK) {
			return -1;
		}

		return f_tell(fil);
	}

	uint32_t read_file(const std::string_view filename, std::span<char> buffer, std::size_t offset = 0) {
		FIL fil;
		UINT bytes_read = 0;

		f_chdrive(_fatvol);

		if (f_open(&fil, filename.data(), FA_OPEN_EXISTING | FA_READ) != FR_OK) {
			if (!mount_disk())
				return 0;

			if (f_open(&fil, filename.data(), FA_OPEN_EXISTING | FA_READ) != FR_OK)
				return 0;
		}

		if (f_lseek(&fil, offset) != FR_OK) {
			f_close(&fil);
			return 0;
		}

		if (f_read(&fil, buffer.data(), buffer.size_bytes(), &bytes_read) != FR_OK) {
			f_close(&fil);
			return 0;
		}

		f_close(&fil);
		return bytes_read;
	}

	bool make_dir(const std::string &path) {
		auto res = f_mkdir(path.c_str());

		if (res == FR_OK || res == FR_EXIST)
			return true;

		if (res == FR_NO_PATH) {
			auto pos = path.find_last_of('/');
			if (pos == std::string::npos)
				return false;
			if (!make_dir(path.substr(0, pos)))
				return false;
		}
		return f_mkdir(path.c_str()) == FR_OK;
	}

	uint32_t write_file(const std::string_view filename, std::span<const char> buffer, uint8_t flags) {
		FIL fil;
		UINT bytes_written = 0;

		f_chdrive(_fatvol);

		// Create dirs
		auto path = std::string(filename);
		if (auto slashpos = path.find_last_of('/'); slashpos != path.npos) {
			make_dir(path.substr(0, slashpos));
		}

		if (f_open(&fil, filename.data(), FA_WRITE | flags) != FR_OK) {
			if (!mount_disk()) {
				pr_err("Failed to mount %.3s\n", _fatvol);
				return 0;
			}

			if (f_open(&fil, filename.data(), FA_WRITE | flags) != FR_OK) {
				pr_err("Failed to open for writing %.*s on %.3s\n", (int)filename.size(), filename.data(), _fatvol);
				return 0;
			}
		}

		auto res = f_write(&fil, buffer.data(), buffer.size_bytes(), &bytes_written);

		auto close_res = f_close(&fil);

		if (res != FR_OK || close_res != FR_OK) {
			pr_err("Failed to write %.*s on %.3s\n", (int)filename.size(), filename.data(), _fatvol);
			return 0;
		}

		return bytes_written;
	}

	uint32_t write_file(const std::string_view filename, std::span<const char> buffer) {
		return write_file(filename, buffer, FA_CREATE_ALWAYS);
	}

	uint32_t update_or_create_file(const std::string_view filename, const std::span<const char> data) {
		return write_file(filename, data, FA_CREATE_ALWAYS);
	}

	uint32_t append_file(const std::string_view filename, std::span<const char> data) {
		return write_file(filename, data, FA_OPEN_APPEND);
	}

	bool delete_file(std::string_view filename) {
		f_chdrive(_fatvol);
		auto res = f_unlink(filename.data());
		if (res != FR_OK) {
			pr_err("Failed to delete file %s\n", filename.data());
			return false;
		}

		pr_dbg("Deleted file %s\n", filename.data());
		return true;
	}

	bool remove_recursive(std::string_view dir) {
		f_chdrive(_fatvol);
		FILINFO info;
		std::array<char, 256> path{};
		std::copy(dir.begin(), dir.end(), path.begin());
		auto res = delete_node(path.data(), path.size(), &info);
		return res == FR_OK;
	}

	std::pair<int32_t, int32_t> get_free_total_space_kb() {
		/* Get volume information and free clusters of drive 1 */
		FATFS *fs = nullptr;
		DWORD free_clust = 0;
		auto res = f_getfree(_fatvol, &free_clust, &fs);

		if (res == FR_OK && fs) {
			auto tot_sect = (fs->n_fatent - 2) * fs->csize;
			auto free_sect = free_clust * fs->csize;
			// Assume 512B sector:
			return {free_sect / 2, tot_sect / 2};

		} else
			pr_err("Error f_getfree returned %d\n", res);

		return {-1, -1};
	}

	void debug_print_disk_info() {
		auto [avail, total] = get_free_total_space_kb();

		if (avail >= 0 && total >= 0) {
			pr_info("Ramdisk: %u/%u KB free/total\n", avail, total);
		}
	}

	void debug_print_fileinfo(FileInfo info) {
		pr_dbg("Sz: %lu, Tm: %04u/%02u/%02u, %02u:%02u:%02u\n",
			   info.size,
			   info.year + 1980,
			   info.month,
			   info.day,
			   info.hour,
			   info.minute,
			   info.second);
	}

	bool opendir(std::string_view path, DIR *dir) {
		if (!dir)
			return false;

		f_chdrive(_fatvol);

		// Force null-termination: FatFS uses const char*
		auto spath = std::string{path};

		if (f_opendir(dir, spath.c_str()) != FR_OK) {
			if (!mount_disk())
				return false;
			if (f_opendir(dir, spath.c_str()) != FR_OK)
				return false;
		}

		return true;
	}

	// Returns false at the end of the dir (or on error)
	bool readdir(DIR *dir, FILINFO *info) {
		if (f_readdir(dir, info) != FR_OK)
			return false;
		return info->fname[0] != '\0';
	}

	void rewinddir(DIR *dir) {
		f_rewinddir(dir);
	}

	bool closedir(DIR *dir) {
		return f_closedir(dir) == FR_OK;
	}

	// Returns false if dir cannot be opened
	bool foreach_file_with_ext(const std::string_view extension, auto action) {
		DIR dj;
		FILINFO fno;

		if (f_opendir(&dj, _fatvol) != FR_OK) {
			if (!mount_disk())
				return false;
			if (f_opendir(&dj, _fatvol) != FR_OK)
				return false;
		}

		while (f_readdir(&dj, &fno) == FR_OK) {
			if (fno.fname[0] == '\0')
				break;
			if (std::string_view{fno.fname}.ends_with(extension)) {
				uint32_t timestamp = rawtimestamp(fno);
				action(fno.fname, timestamp, fno.fsize);
			}
		}

		f_closedir(&dj);
		return true;
	}

	// Returns false if dir cannot be opened
	bool foreach_dir_entry(const std::string_view path, auto action) {
		DIR dj;
		FILINFO fno;

		f_chdrive(_fatvol);

		auto full_path = std::string(path);
		// pr_trace("FatFS: scanning dir %s\n", full_path.c_str());

		if (f_opendir(&dj, full_path.c_str()) != FR_OK) {
			if (!mount_disk())
				return false;
			if (f_opendir(&dj, full_path.c_str()) != FR_OK)
				return false;
		}

		f_rewinddir(&dj);
		while (f_readdir(&dj, &fno) == FR_OK) {
			if (fno.fname[0] == '\0')
				break;
			auto entry_type = (fno.fattrib & AM_DIR) ? DirEntryKind::Dir : DirEntryKind::File;
			uint32_t timestamp = rawtimestamp(fno);

			// pr_trace("Found dir entry %s type %d\n", fno.fname, entry_type);

			action(fno.fname, timestamp, fno.fsize, entry_type);
		}

		// Releases the dir's lock slot (FF_FS_LOCK)
		f_closedir(&dj);
		return true;
	}

	bool
	foreach_dir_entry_recursive(const std::string_view path, auto action, unsigned max_depth, unsigned cur_depth = 0) {
		if (cur_depth >= max_depth) {
			return false;
		}

		return foreach_dir_entry(
			path, [=, this](std::string_view filename, uint32_t filesize, uint32_t tmstmp, DirEntryKind kind) {
				std::string fullpath;
				if (path.length())
					fullpath = std::string(path) + std::string("/") + std::string(filename);
				else
					fullpath = std::string(filename);

				if (kind == DirEntryKind::File) {
					action(fullpath, filesize, tmstmp, kind);
				}

				else if (kind == DirEntryKind::Dir)
				{
					foreach_dir_entry_recursive(fullpath, action, max_depth, cur_depth + 1);
				}
			});
	}

	void print_dir(std::string_view path, unsigned max_depth, unsigned cur_depth = 0) {
		cur_depth++;

		if (cur_depth == max_depth)
			return;

		foreach_dir_entry(path,
						  [=, this](std::string_view filename, uint32_t filesize, uint32_t tmstmp, DirEntryKind kind) {
							  for (auto i = 0u; i < cur_depth - 1; i++)
								  pr_dbg("  ");

							  if (kind == DirEntryKind::File)
								  pr_dbg("%.*s\t%u\t%x\n", filename.size(), filename.data(), filesize, tmstmp);

							  else if (kind == DirEntryKind::Dir) {
								  pr_dbg("%.*s/\n", filename.size(), filename.data());
								  std::string dirpath = std::string(path) + std::string(filename) + std::string("/");
								  print_dir(dirpath, max_depth, cur_depth);
							  }
						  });
	}
};
