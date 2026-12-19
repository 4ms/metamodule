#pragma once
#include "core_intercom/intercore_devicesettings_message.hh"
#include "core_intercom/intercore_modulefs_message.hh"
#include "core_intercom/intercore_types.hh"
#include "ld.h"
#include "param_block.hh"
#include "usb/usb_connection_status_block.hh"
#include <cstddef>
#include <cstdint>

struct ConcurrentBuffer;

// Objects shared between the aarch64 main cores (A64) and cortex-m coprocessor (Copro)
//
// The A64 creates them in .sharedmem (DDR, non-cacheable on both cores) and publishes pointers
// to them in SharedIndex (also in .sharedmem), and then starts the copro.
// We can't use MP1's SharedMemoryS::ptrs method because pointer sizes are different in A64 vs. copro.
// Each core can fill in its own SharedMemoryS::ptrs from this.

namespace MetaModule
{

struct IntercoreStorageMessage;
struct DevDriveBlock;

struct SharedIndex {
	static constexpr uint32_t ValidMagic = 0x5EA4ED01;
	uint32_t magic; // set by the A64 once the pointers below are valid

	InterCorePtr32<IntercoreStorageMessage> storage_message;		// FileStorageProxy (A64) <-> PatchStorage (Copro)
	InterCorePtr32<DoubleBufParamBlock> param_blocks;				// Controls (Copro) -> audio (A64)
	InterCorePtr32<DevDriveBlock> dev_drive_msgs;					// USB device (Copro) <-> developer drive (A64)
	InterCorePtr32<DeviceSettingsMessage> device_settings_message;	// USB settings: GUI (A64) -> Copro
	InterCorePtr32<UsbConnectionStatusBlock> usb_connection_status; // USB status: Copro -> GUI (A64)
	InterCorePtr32<ConcurrentBuffer> console_buffers; // [3]: A64 core 0, A64 core 1, Copro -> Copro (console)

	// [2]: modules' libc file access on the SD card and USB drive (not on MP2 yet)
	InterCorePtr32<IntercoreModuleFS::IccMessage> module_fs_messages;

	// prox: the A53s have given the M7 the console UART (in the RDC), so it sends the console buffers to it
	// (core_m7/console_drain.hh). (On MP2, the Copro always has it.)
	volatile uint32_t copro_has_console_uart;

	// prox: the button LEDs' colors (R, G, B), GUI (A53s) -> M7, which sends them to the LED drivers. In the order of
	// conf/led_driver_conf.hh's ButtonLeds: BUT1-8, KNOBSET, PLAY. (Not on MP2)
	static constexpr unsigned NumButtonLeds = 10;
	volatile uint8_t button_leds[NumButtonLeds][3];
};
static_assert(sizeof(SharedIndex) == 68);

// The console buffers: for all cores, so the same layout on the A64 and the Copro
inline constexpr unsigned NumConsoleBuffers = 3;

// Both cores use these directly, so they must have the same layout on the A64 and the Copro
static_assert(sizeof(DeviceSettingsMessage) == 12);
static_assert(sizeof(UsbConnectionStatusBlock) == 1360);

// Both cores use ParamBlock directly, so it must have the same layout on the 64-bit A64 and the
// 32-bit Copro (no pointers, size_t, or long). If these fail after a change to Params or MetaParams,
// check that both cores agree before updating the numbers.
static_assert(sizeof(Params) == Params_Size);
static_assert(sizeof(MetaParams) == 112 + PanelDef::NumEncoders);
static_assert(offsetof(ParamBlock, metaparams) == sizeof(Params) * StreamConf::Audio::MaxBlockSize);
static_assert(alignof(ParamBlock) == 64);

// At the start of the shared region (SHAREDMEM), where both cores see it.
// Deliberately not a defined object: InterCorePtr32 has a default member initializer, so
// a defined object would get a static constructor on *each* core, and the Copro's would wipe
// the pointers the A64 published. The A64 sets every field explicitly before starting the Copro.
inline SharedIndex &shared_index() {
	return *reinterpret_cast<SharedIndex *>(SHAREDMEM);
}

} // namespace MetaModule
