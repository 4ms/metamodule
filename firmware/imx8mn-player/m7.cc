#include "m7.hh"
#include "core_m7/m7_shared.hh"
#include "drivers/copro_control.hh"
#include "platform.hh"
#include <cstdio>

extern "C" const uint8_t m7_firmware[];		// m7_firmware.S
extern "C" const uint8_t m7_firmware_end[]; // m7_firmware.S

namespace M7
{

namespace
{
// Non-cacheable (and zeroed at startup: mmu.cc)
__attribute__((section(".noncachable"))) Shared shared;
} // namespace

bool start() {
	using mdrivlib::CoproController;

	auto size = size_t(m7_firmware_end - m7_firmware);
	printf("M7: loading %zu bytes to its ITCM and starting\n", size);
	if (!CoproController::reset()) {
		printf("M7: TF-A couldn't hold it in reset\n");
		return false;
	}
	CoproController::load_firmware({m7_firmware, size}, CoproController::ITCM_A53);

	// Where the shared memory is: in its vector table (while it's in reset, the A53s can write its TCMs)
	auto vectors = reinterpret_cast<volatile uint32_t *>(CoproController::ITCM_A53);
	vectors[SharedAddrVector] = uint32_t(reinterpret_cast<uintptr_t>(&shared));
	shared = {};
	mdrivlib::dsb_sy();

	CoproController::start();

	auto crumbs = reinterpret_cast<uintptr_t>(shared.breadcrumbs);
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

	// Its clock: its cycle counter over 10ms of the A53s' timer
	volatile auto &s = shared;
	auto ticks_per_sec = Platform::ticks_per_sec();
	auto t0 = Platform::ticks();
	auto c0 = s.cycles;
	auto h0 = s.heartbeat;
	while (Platform::ticks() - t0 < ticks_per_sec / 100)
		;
	auto t1 = Platform::ticks();
	auto c1 = s.cycles;
	auto h1 = s.heartbeat;
	auto secs = double(t1 - t0) / double(ticks_per_sec);

	printf("M7: reset handler ran after %d us, main() after %d us. Running at %.1f MHz (%u heartbeats in 10 ms)\n",
		   int(reset_us),
		   int(main_us),
		   double(c1 - c0) / secs / 1e6,
		   unsigned(h1 - h0));
	return h1 != h0;
}

} // namespace M7
