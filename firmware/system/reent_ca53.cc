// prox's version of system/reent_mm.cc (MP2's is reent_ca35.cc): which process is running on an A53 core (its main
// loop, or one of its interrupts), and the state the C and C++ runtimes keep per thread, kept per process: errno,
// and the C++ exception handling globals (the stack of caught exceptions, and the uncaught count). The toolchain's
// versions are single, shared by everything.
//
// The processes are MP1's (reent_mm.hh): the GUI is core 1's main loop (Core1Main), and its SGI handler reads the
// patch's GUI elements (Core1ReadPatchElements). Cores 2 and 3 only play audio (core_a53/audio_cores.hh): they count
// as Core1Audio. prox doesn't run async threads yet.

#include "conf/codec_sai_conf.hh"
#include "core_a7/smp_api.hh"
#include "drivers/smp.hh"
#include "drivers/stm32xx.h"
#include "reent_mm.hh"
#include <array>
#include <cstdint>

namespace MetaModule
{

namespace
{
bool is_active(IRQn_Type irqn) {
	return GIC_GetIRQStatus(irqn) & 0b10;
}

// The audio interrupt: the SDMA's (src/prox/conf/codec_sai_conf.hh)
IRQn_Type audio_irqn() {
	constexpr IRQn_Type irqs[] = SDMAARM_IRQS;
	return irqs[codec_sai_conf.sdma_num - 1];
}
} // namespace

Processes get_current_proc() {
	uint64_t mpidr;
	asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));

	// An interrupt stays active while one that preempted it runs, so check the higher priority ones first
	auto core = mpidr & 0b11;
	if (core >= 2)
		return Processes::Core1Audio;
	if (core == 1) {
		if (is_active(mdrivlib::SMPControl::IRQn(SMPCommand::ReadPatchGuiElements)))
			return Processes::Core1ReadPatchElements;
		return Processes::Core1Main;

	} else {
		if (is_active(audio_irqn()))
			return Processes::Core0Audio;
		return Processes::Core0Main;
	}
}

int get_current_proc_id() {
	return static_cast<int>(get_current_proc());
}

namespace
{
std::array<int, NUM_PROCESSES> errnos{};
}

} // namespace MetaModule

// Replaces system/libc_stub.c's
extern "C" int *__errno() {
	return &MetaModule::errnos[MetaModule::get_current_proc_id()];
}

// libsupc++'s (unwind-cxx.h): replacing both functions replaces its eh_globals.o
namespace __cxxabiv1
{
struct __cxa_exception;

struct __cxa_eh_globals {
	__cxa_exception *caughtExceptions;
	unsigned int uncaughtExceptions;
};

namespace
{
std::array<__cxa_eh_globals, MetaModule::NUM_PROCESSES> eh_globals{};
}

extern "C" __cxa_eh_globals *__cxa_get_globals_fast() noexcept {
	return &eh_globals[MetaModule::get_current_proc_id()];
}

extern "C" __cxa_eh_globals *__cxa_get_globals() noexcept {
	return &eh_globals[MetaModule::get_current_proc_id()];
}
} // namespace __cxxabiv1
