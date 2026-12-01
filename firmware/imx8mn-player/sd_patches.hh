#pragma once
// Patches on the SD card (sd_patches.cc)
#include <string>
#include <vector>

namespace SDPatches
{

struct PatchText {
	std::string name; // the file name, without .yml
	std::string yaml;
};

// Mounts the SD card and reads the patches on it, found the way the MetaModule finds them: FatFileIO on
// SDCardOps, then PatchFileIO::add_directory. That's the .yml patch files in the root of the card's FAT
// partition, and in folders one level down (e.g. /patches/Djembe4verb.yml). Prints what it finds. Returns none
// if there's no card, or no patches on it.
std::vector<PatchText> read();

} // namespace SDPatches
