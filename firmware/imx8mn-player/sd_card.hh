#pragma once
// The SD card's FAT partition (sd_card.cc), for the patches (sd_patches.cc) and plugins (plugins.cc) on it

class FatFileIO;

namespace SDCard
{

// The firmware's FatFileIO on SDCardOps (src/fs/fatfs), as the MetaModule mounts the SD card. Mounts it on the
// first call. Returns nullptr if there's no card, or no FAT partition on it.
FatFileIO *mount();

} // namespace SDCard
