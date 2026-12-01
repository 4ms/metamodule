// Patches on the SD card, through the firmware's own code: FatFileIO on SDCardOps (sd_card.cc), and PatchFileIO
// (src/patch_file) to find them.
#include "sd_patches.hh"
#include "fs/fatfs/fat_file_io.hh"
#include "patch_file/patch_fileio.hh"
#include "platform.hh"
#include "sd_card.hh"
#include <cstdio>
#include <span>

namespace SDPatches
{

using namespace MetaModule;

std::vector<PatchText> read() {
	auto t0 = Platform::ticks();
	auto card = SDCard::mount();
	if (!card)
		return {};
	auto &sdcard = *card;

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
