#pragma once
// The SD card driver (mdrivlib's drivers/sdcard.hh, for patches on the SD card) cleans and invalidates the data
// cache around its DMA. The simulator's stubs have a drivers/cache.hh that does nothing, so this forwards to
// mdrivlib's.
#include "../../../lib/mdrivlib/target/imx8mn_ca53/drivers/cache.hh"
