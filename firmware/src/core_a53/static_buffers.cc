#include "static_buffers.hh"
#include "core_intercom/copro_stack_usage.hh"
#include "memory/ram_buffer.hh"
#include <array>
#include <memory>

namespace MetaModule::StaticBuffers
{

__attribute__((section(".framebuffers"))) alignas(4096)
std::array<uint32_t, ScreenBufferConf::width * ScreenBufferConf::height> framebuffer;
alignas(4096) std::array<lv_color_t, LvglDrawBufferPixels> lvgl_draw_buffer;

__attribute__((section(".sharedmem"))) IntercoreStorageMessage storage_message;
__attribute__((section(".sharedmem"))) std::array<char, 1024 * 1024> raw_patch_data;
__attribute__((section(".sharedmem"))) std::array<char, 256 * 1024> storage_list_buffer;

__attribute__((section(".sharedmem"))) DevDriveBlock dev_drive_block;

// Modules' libc file access (fs_proxy.hh): the messages to the M7, and the buffers it reads into and writes from
__attribute__((section(".sharedmem"))) std::array<IntercoreModuleFS::IccMessage, 2> module_fs_messages;
__attribute__((section(".sharedmem"))) std::array<uint8_t, 128 * 1024> module_fs_buffer_core0;
__attribute__((section(".sharedmem"))) std::array<uint8_t, 128 * 1024> module_fs_buffer_core1;

DirTree<FileEntry> dir_tree;

// The M7 reads files into it, so it's in memory shared with the M7. Same size as MP1's FW buffer.
namespace
{
__attribute__((section(".sharedmem"))) std::array<uint8_t, 20 * 1024 * 1024> fw_buffer_mem;
}
std::span<uint8_t> fw_buffer{fw_buffer_mem};

// DMA buffers: in non-cacheable memory
__attribute__((section(".dmabuf"))) StreamConf::Audio::AudioInBlock audio_in_dma_block;
__attribute__((section(".dmabuf"))) StreamConf::Audio::AudioOutBlock audio_out_dma_block;

// The M7 writes these (controls)
__attribute__((section(".sharedmem"))) DoubleBufParamBlock param_blocks{};
SyncParams sync_params;

__attribute__((section(".sharedmem"))) DeviceSettingsMessage icc_device_settings_message;
__attribute__((section(".sharedmem"))) UsbConnectionStatusBlock usb_connection_status;

__attribute__((section(".sharedmem"))) std::array<ConcurrentBuffer, 3> console_buffers;
static_assert(sizeof(ConcurrentBuffer) == ConcurrentBuffer::Size + 8, "Same on the A53s and M7");

// Same as MP1's (src/core_a7/static_buffers.cc)
void init() {
	// .sharedmem isn't loaded or cleared at startup
	icc_device_settings_message = {};
	std::construct_at(&usb_connection_status);

	// (Only the positions: the data needn't be cleared)
	for (auto &buff : console_buffers) {
		buff.write_pos = 0;
		buff.read_pos = 0;
	}

	for (auto &block : param_blocks) {
		for (auto &param : block.params) {
			param.clear();
		}
		block.metaparams.clear();

		// FIXME: no jack sense yet. Report all jacks as patched (as MP1 does when it can't read the
		// jack sense chip), so the patch's inputs and outputs are used.
		block.metaparams.jack_senses = 0xFFFFFFFF;
	}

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
}

} // namespace MetaModule::StaticBuffers

namespace MetaModule
{

// The buffer for loading files (memory/ram_buffer.hh): fw_buffer, which the M7 reads files into
std::span<uint8_t> get_ram_buffer() {
	return StaticBuffers::fw_buffer;
}

// The M7's stack usage, for the System Info page (core_intercom/copro_stack_usage.hh).
// TODO: the M7 could fill its stack with a canary at startup, as MP1's M4 does
CoproStackUsage copro_stack_usage() {
	return {};
}

} // namespace MetaModule
