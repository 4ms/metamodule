#include "m7.hh"
#include "core_m7/m7_shared.hh"
#include "core_m7/mu.hh"
#include "drivers/copro_control.hh"
#include "drivers/interrupt.hh"
#include "drivers/interrupt_control.hh"
#include "fsl_clock.h"
#include "platform.hh"
#include <atomic>
#include <cstdio>

extern "C" const uint8_t m7_firmware[];		// m7_firmware.S
extern "C" const uint8_t m7_firmware_end[]; // m7_firmware.S

namespace M7
{

namespace
{
// Non-cacheable (and zeroed at startup: mmu.cc)
__attribute__((section(".noncachable"))) Shared shared;

constexpr uint32_t M7ClockHz = 600'000'000;

// The M7's clocks, as NXP's EVK examples set them up (clock_config.c), but from the A53s, which own the PLLs (the
// player sets AUDIO_PLL1 for the SAI, for example): the M7 on SYSTEM_PLL3 (600MHz), and its console (UART4) on
// SYSTEM_PLL1 / 10 (80MHz). And the gates for UART4 and the MU. The M7 is held in reset meanwhile.
void init_clocks() {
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

//
// Messages (MU, the A53s' side)
//
std::atomic<Receiver> receiver{nullptr};

void mu_isr() {
	auto &mu = MU::a53_side();
	if (mu.SR & MU::SR_RF(0)) {
		auto msg = mu.RR[0];
		if (auto r = receiver.load(std::memory_order_acquire))
			r(msg);
	}
}

void init_messages() {
	using mdrivlib::InterruptControl;
	using mdrivlib::InterruptManager;
	InterruptManager::register_isr(MU_A53_IRQn, mu_isr);
	// (Below the SAI's DMA interrupt, priority 0)
	InterruptControl::set_irq_priority(MU_A53_IRQn, 2, 0);
	InterruptControl::enable_irq(MU_A53_IRQn, InterruptControl::LevelTriggered);
	MU::a53_side().CR = MU::CR_RIE(0);
}
} // namespace

bool send(uint32_t msg, uint32_t timeout_us) {
	auto &mu = MU::a53_side();
	auto t0 = Platform::ticks();
	auto timeout = uint64_t(timeout_us) * Platform::ticks_per_sec() / 1'000'000;
	while (!(mu.SR & MU::SR_TE(0))) {
		if (Platform::ticks() - t0 > timeout)
			return false;
	}
	mu.TR[0] = msg;
	return true;
}

void set_receiver(Receiver r) {
	receiver.store(r, std::memory_order_release);
}

bool start() {
	using mdrivlib::CoproController;

	auto size = size_t(m7_firmware_end - m7_firmware);
	printf("M7: loading %zu bytes to its ITCM and starting\n", size);
	if (!CoproController::reset()) {
		printf("M7: TF-A couldn't hold it in reset\n");
		return false;
	}
	init_clocks();
	CoproController::load_firmware({m7_firmware, size}, CoproController::ITCM_A53);

	// Where the shared memory is: in its vector table (while it's in reset, the A53s can write its TCMs)
	auto vectors = reinterpret_cast<volatile uint32_t *>(CoproController::ITCM_A53);
	vectors[SharedAddrVector] = uint32_t(reinterpret_cast<uintptr_t>(&shared));
	shared = {};
	shared.cpu_hz = M7ClockHz;
	mdrivlib::dsb_sy();

	init_messages();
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

//
// Message test
//
namespace
{
std::atomic<uint32_t> last_answer{0};
std::atomic<uint32_t> answers{0};

void count_answer(uint32_t msg) {
	last_answer.store(msg, std::memory_order_relaxed);
	answers.fetch_add(1, std::memory_order_release);
}
} // namespace

void test_messages(unsigned num) {
	set_receiver(count_answer);
	auto ticks_per_us = double(Platform::ticks_per_sec()) / 1e6;
	uint64_t total = 0, max = 0;
	unsigned wrong = 0, lost = 0;

	for (unsigned i = 0; i < num; i++) {
		auto before = answers.load(std::memory_order_acquire);
		auto msg = 0x1000 + i;
		auto t0 = Platform::ticks();
		if (!send(msg)) {
			lost++;
			continue;
		}
		while (answers.load(std::memory_order_acquire) == before) {
			if (Platform::ticks() - t0 > Platform::ticks_per_sec() / 100)
				break;
		}
		auto t = Platform::ticks() - t0;
		if (answers.load(std::memory_order_acquire) == before) {
			lost++;
			continue;
		}
		if (last_answer.load(std::memory_order_relaxed) != msg + 1)
			wrong++;
		total += t;
		max = std::max(max, t);
	}
	set_receiver(nullptr);

	auto ok = num - lost;
	printf("M7: %u messages: %u answered (%u wrong), %u lost. Round trip %.2f us avg, %.2f us max (M7 counted %u)\n",
		   num,
		   ok,
		   wrong,
		   lost,
		   ok ? double(total) / ok / ticks_per_us : 0.0,
		   double(max) / ticks_per_us,
		   unsigned(shared.messages));
}

} // namespace M7
