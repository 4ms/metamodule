#include "conf/ramdisk_conf.hh"
#include "console/concurrent_buffer.hh"
#include "core_intercom/intercore_devicesettings_message.hh"
#include "core_intercom/intercore_message.hh"
#include "core_intercom/intercore_modulefs_message.hh"
#include "ld.h"
#include "memory/ram_buffer.hh"
#include "param_block.hh"
#include "patch_file/patch_dir_list.hh"
#include "sync_params.hh"
#include "usb/dev_drive_block.hh"
#include "usb/usb_connection_status_block.hh"
#include "wifi/wifi_live_block.hh"
#include <array>

namespace MetaModule
{

// StaticBuffers sets up our regions of memory that have specific requirements in the target chip architecture.
// The sections are defined in the linker file.
namespace StaticBuffers
{

//If DMA Burst mode is enabled, See RM sec 18.3.12;
//The burst configuration has to be selected in order to respect the AHB protocol, where bursts must not cross the 1 Kbyte address boundary because the minimum address space that can be allocated to a single slave is 1 Kbyte. This means that the 1-Kbyte address boundary must not be crossed by a burst block transfer, otherwise an AHB error is generated, that is not reported by the DMA registers.

__attribute__((section(".sysram"))) StreamConf::Audio::AudioInBlock audio_in_dma_block{};
__attribute__((section(".sysram"))) StreamConf::Audio::AudioOutBlock audio_out_dma_block{};
__attribute__((section(".ddma"))) std::array<char, 1024 * 1024> raw_patch_data;

__attribute__((section(".ddma"))) IntercoreStorageMessage icc_shared_message;
__attribute__((section(".ddma"))) IntercoreModuleFS::Message icc_module_fs_message_core0;
__attribute__((section(".ddma"))) IntercoreModuleFS::Message icc_module_fs_message_core1;
// The SD Card DMA needs word-aligned buffers
__attribute__((section(".ddma"))) alignas(4) std::array<uint8_t, 128 * 1024> module_fs_buffer_core0;
__attribute__((section(".ddma"))) alignas(4) std::array<uint8_t, 128 * 1024> module_fs_buffer_core1;

__attribute__((section(".ddma"))) PatchDirList patch_dir_list;

__attribute__((section(".ddma"))) DirTree<FileEntry> dir_tree;

__attribute__((section(".sysram"))) DoubleBufParamBlock param_blocks{};
__attribute__((section(".sysram"))) SyncParams sync_params;

__attribute__((section(".virtdrive"))) RamDisk<RamDiskSizeBytes, RamDiskBlockSize> virtdrive;

__attribute__((section(".consolebuf"))) ConcurrentBuffer console_a7_0_buff{};
__attribute__((section(".consolebuf"))) ConcurrentBuffer console_a7_1_buff{};
__attribute__((section(".consolebuf"))) ConcurrentBuffer console_m4_buff{};

// Shadow framebuffer for UVC video streaming, accessible from both A7 and M4.
#ifdef USE_UVC_FORMAT_BGR3
__attribute__((section(".ddma"))) alignas(64) std::array<uint8_t, 320 * 240 * 3> uvc_shadow_framebuffer{};
#else
__attribute__((section(".ddma"))) alignas(64) std::array<uint8_t, 320 * 240 * 2> uvc_shadow_framebuffer{};
#endif

__attribute__((section(".ddma"))) DeviceSettingsMessage icc_device_settings_message;

// Cross-core USB connection status: written by the M4, read by the A7 GUI/SDK.
__attribute__((section(".ddma"))) UsbConnectionStatusBlock usb_connection_status;

__attribute__((section(".ddma"))) DevDriveBlock dev_drive_block;
__attribute__((section(".ddma"))) WifiLiveBlock wifi_live;

void init() {
	for (auto &block : param_blocks) {
		for (auto &param : block.params) {
			param.clear();
		}
		block.metaparams.clear();
	}

	//clear buffers
	for (auto &buff : audio_out_dma_block.codec) {
		for (auto &frame : buff)
			frame = StreamConf::Audio::AudioOutFrame{};
	}

	for (auto &buff : audio_out_dma_block.ext_codec) {
		for (auto &frame : buff)
			frame = StreamConf::Audio::AudioOutFrame{};
	}

	for (auto &buff : audio_in_dma_block.codec) {
		for (auto &frame : buff)
			frame = StreamConf::Audio::AudioInFrame{};
	}

	for (auto &buff : audio_in_dma_block.ext_codec) {
		for (auto &frame : buff)
			frame = StreamConf::Audio::AudioInFrame{};
	}

	console_a7_0_buff.write_pos = 0;
	console_a7_0_buff.read_pos = 0;
	console_a7_1_buff.write_pos = 0;
	console_a7_1_buff.read_pos = 0;
	console_m4_buff.write_pos = 0;
	console_m4_buff.read_pos = 0;
}

}; // namespace StaticBuffers

// The FW buffer region (non-cacheable)
std::span<uint8_t> get_ram_buffer() {
	return {reinterpret_cast<uint8_t *>(_FWBUFFER), FWBUFFER_SZ};
}

} // namespace MetaModule
