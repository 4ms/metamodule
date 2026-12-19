#pragma once
#include "conf/console_uart_conf.hh"
#include "conf/hsem_conf.hh"
#include "console.hh"
#include "console/uart_log.hh"
#include "core_intercom/shared_index.hh"
#include "drivers/copro_control.hh"
#include "drivers/hsem.hh"
#include "drivers/intercore_hw.hh"
#include "drivers/ipcc.hh"
#include "fsl_clock.h"
#include "ld.h"
#include "static_buffers.hh"
#include <array>
#include <cstdio>

extern "C" const uint8_t m7_firmware[];		// m7_firmware.S
extern "C" const uint8_t m7_firmware_end[]; // m7_firmware.S

namespace MetaModule
{

// The M7's clocks, as NXP's EVK examples set them up (clock_config.c), but from the A53s, which own the PLLs (the
// audio sets AUDIO_PLL1, for example): the M7 on SYSTEM_PLL3 (600MHz), and its debug UART (UART4) on SYSTEM_PLL1 /
// 10 (80MHz). And the gates for UART4 and the MU. The M7 is held in reset meanwhile.
inline void init_m7_clocks() {
	// SYSTEM_PLL3: the boot ROM doesn't start it, but U-Boot does (600MHz)
	if (CLOCK_IsPllBypassed(CCM_ANALOG, kCLOCK_SysPll3InternalPll1BypassCtrl)) {
		const ccm_analog_integer_pll_config_t pll3_600MHz = {
			.refSel = kANALOG_PllRefOsc24M, .mainDiv = 300, .preDiv = 3, .postDiv = 2};
		CLOCK_InitSysPll3(&pll3_600MHz);
	}
	CLOCK_SetRootDivider(kCLOCK_RootM7, 1, 1);
	CLOCK_SetRootMux(kCLOCK_RootM7, kCLOCK_M7RootmuxSysPll3);

	CLOCK_SetRootDivider(kCLOCK_RootUart4, 1, 1);
	CLOCK_SetRootMux(kCLOCK_RootUart4, kCLOCK_UartRootmuxSysPll1Div10);
	CLOCK_EnableClock(kCLOCK_Uart4);

	CLOCK_EnableClock(kCLOCK_Mu);
}

// NXP's TF-A (the EVK's, on the SOM's eMMC) also changes the RDC's peripheral permissions when it starts the M7: it
// gives SAI3 to the M7 only (for NXP's audio examples), which p1's codec is on, so the A53s' first access to it is a
// bus error. These put them back as they were (the A53s may write the RDC), and report what TF-A changed.
using RdcPermissions = std::array<uint32_t, sizeof(RDC_Type::PDAP) / sizeof(RDC_Type::PDAP[0])>;

inline RdcPermissions read_rdc_permissions() {
	RdcPermissions perms;
	for (unsigned i = 0; i < perms.size(); i++)
		perms[i] = RDC->PDAP[i];
	return perms;
}

inline void restore_rdc_permissions(const RdcPermissions &before) {
	for (unsigned i = 0; i < before.size(); i++) {
		auto now = RDC->PDAP[i];
		if (now != before[i]) {
			printf("M7: TF-A changed peripheral %u's RDC permissions (%08x, was %08x): restoring them\n",
				   i,
				   unsigned(now),
				   unsigned(before[i]));
			RDC->PDAP[i] = before[i];
		}
	}
}

// The console UART: TF-A gives it to us only (in the RDC). Gives it to the M7 too, which sends the console buffers to it
// (core_m7/console_drain.hh). We still read its RX, and write to it directly until then. Returns whether it took.
inline bool share_console_uart_with_m7() {
	constexpr uint32_t M7Access = RDC_PDAP_D1R_MASK | RDC_PDAP_D1W_MASK;
	auto &pdap = RDC->PDAP[ConsoleUartRdcPeriph];
	auto before = pdap;
	pdap = before | M7Access;
	auto now = pdap;
	if ((now & M7Access) != M7Access) {
		printf("M7: can't give it the console UART (UART2's RDC permissions: %08x, were %08x)\n",
			   unsigned(now),
			   unsigned(before));
		return false;
	}
	return true;
}

// Loads the M7 firmware (embedded in ours) to its region in DDR and starts it, after setting up what it shares with
// us. MP2's start_m33() (core_a35/copro.hh).
inline bool start_m7() {
	using mdrivlib::CoproController;

	// Park the M7 before (re)initializing what it uses
	if (!CoproController::reset()) {
		printf("M7: TF-A can't stop it: not starting it\n");
		return false;
	}
	init_m7_clocks();

	mdrivlib::IntercoreHW::init();
	mdrivlib::HWSemaphoreGlobalBase::init_peripheral();
	mdrivlib::IPCC_<1>::init_peripheral();
	A53Console::use_hsem_lock();

	// The shared objects, in .sharedmem, and the index of pointers to them that the M7 reads
	StaticBuffers::storage_message = {};
	StaticBuffers::dev_drive_block.reset();
	for (auto &msg : StaticBuffers::module_fs_messages)
		msg = IntercoreModuleFS::IccMessage{};

	auto &index = shared_index();
	index.storage_message = &StaticBuffers::storage_message;
	index.param_blocks = &StaticBuffers::param_blocks;
	index.dev_drive_msgs = &StaticBuffers::dev_drive_block;
	index.device_settings_message = &StaticBuffers::icc_device_settings_message;
	index.usb_connection_status = &StaticBuffers::usb_connection_status;
	index.console_buffers = StaticBuffers::console_buffers.data();
	index.module_fs_messages = StaticBuffers::module_fs_messages.data();
	index.copro_has_console_uart = 0;
	for (auto &led : index.button_leds) {
		for (auto &c : led)
			c = 0;
	}
	index.magic = SharedIndex::ValidMagic;

	auto size = size_t(m7_firmware_end - m7_firmware);
	printf("M7: loading %zu bytes to 0x%08x and starting\n", size, unsigned(M7_REGION));
	auto rdc_permissions = read_rdc_permissions();
	CoproController::load_and_start_ddr({m7_firmware, size}, M7_REGION);
	restore_rdc_permissions(rdc_permissions);

	auto &hw = mdrivlib::IntercoreHW::get();
	auto crumbs = reinterpret_cast<uintptr_t>(&hw.m7_breadcrumbs[0]);
	auto reset_us = CoproController::wait_for_breadcrumb(crumbs, 0, CoproController::BreadcrumbResetRan, 100);
	auto main_us = CoproController::wait_for_breadcrumb(crumbs, 1, CoproController::BreadcrumbReachedMain, 1000);
	if (reset_us < 0) {
		printf("M7: reset handler DID NOT RUN\n");
		return false;
	}
	if (main_us < 0) {
		printf("M7: reset handler ran, main() NOT REACHED\n");
		return false;
	}

	// Our cores write to their console buffers, as the M7 does, and the M7 sends them on to the UART. (After TF-A's
	// RDC changes for the M7, which restore_rdc_permissions() put back.)
	if (share_console_uart_with_m7()) {
		index.copro_has_console_uart = 1;
		A53Console::enable_buffers();
	} else
		printf("M7: its console output is lost; ours goes to the UART directly\n");
	return true;
}

} // namespace MetaModule
