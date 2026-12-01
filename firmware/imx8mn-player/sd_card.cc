#include "sd_card.hh"
// The firmware's filesystem headers first: the device header (which the SD driver includes) defines USB, which
// would clobber MetaModule::Volume::USB
#include "fs/fatfs/fat_file_io.hh"
//
#include "conf/sdcard_conf.hh"
#include "fs/fatfs/sdcard_ops.hh"
#include <cstdio>

// FatFS timestamps (the player only reads files)
extern "C" DWORD get_fattime() {
	return ((2026 - 1980) << 25) | (1 << 21) | (1 << 16);
}

namespace SDCard
{

FatFileIO *mount() {
	static MetaModule::SDCardOps<MetaModule::SDCardConf> sd_ops;
	static FatFileIO sdcard{&sd_ops, MetaModule::Volume::SDCard};
	static bool tried = false, mounted = false;

	if (!tried) {
		tried = true;
		mounted = sdcard.mount_disk();
		if (!mounted)
			printf("No SD card, or no FAT partition on it\n");
	}
	return mounted ? &sdcard : nullptr;
}

} // namespace SDCard
