// Patches on the SD card, through the firmware's own code: FatFileIO on SDCardOps (src/fs/fatfs), and
// PatchFileIO (src/patch_file) to find them.
#include "sd_patches.hh"
// The firmware's filesystem headers first: the device header (which the SD driver includes) defines USB, which
// would clobber MetaModule::Volume::USB
#include "fs/fatfs/fat_file_io.hh"
#include "patch_file/patch_fileio.hh"
//
#include "conf/sdcard_conf.hh"
#include "fs/fatfs/sdcard_ops.hh"
#include "platform.hh"
#include <cstdio>
#include <span>

// FatFS timestamps (the player only reads files)
extern "C" DWORD get_fattime() {
	return ((2026 - 1980) << 25) | (1 << 21) | (1 << 16);
}

namespace SDPatches
{

using namespace MetaModule;

std::vector<PatchText> read() {
	static SDCardOps<SDCardConf> sd_ops;
	static FatFileIO sdcard{&sd_ops, Volume::SDCard};

	auto t0 = Platform::ticks();
	if (!sdcard.mount_disk()) {
		printf("No SD card, or no FAT partition on it\n");
		return {};
	}

	PatchDir root; // (name "": the root)
	PatchFileIO::add_directory(sdcard, root);

	std::vector<PatchText> patches;
	uint32_t bytes = 0;
	auto read_dir = [&](PatchDir const &dir) {
		for (auto &file : dir.files) {
			auto path = dir.name + "/" + file.filename;
			std::string yaml(file.filesize, '\0');
			std::span<char> buffer{yaml};
			uint32_t timestamp = 0;
			if (!PatchFileIO::read_file(buffer, sdcard, path, &timestamp)) {
				printf("  %s: couldn't read it\n", path.c_str());
				continue;
			}
			yaml.resize(buffer.size());
			bytes += buffer.size();
			printf("  %-40s %6u bytes  \"%s\"\n", path.c_str(), unsigned(buffer.size()), file.patchname.c_str());

			// Named by the file, as the built-in patches are
			auto name = std::string_view{file.filename};
			name.remove_suffix(4); // .yml
			patches.push_back({std::string(name), std::move(yaml)});
		}
	};
	read_dir(root);
	for (auto &dir : root.dirs)
		read_dir(dir);

	auto ms = double(Platform::ticks() - t0) * 1000.0 / double(Platform::ticks_per_sec());
	printf("SD card: %zu patches (%u kB): mounted, found and read in %.0f ms\n",
		   patches.size(),
		   unsigned(bytes / 1024),
		   ms);
	return patches;
}

} // namespace SDPatches
