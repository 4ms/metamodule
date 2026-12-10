#include "coreproc_plugin/async_thread_control.hh"
#include "console/pr_dbg.hh"
#include "drivers/interrupt.hh"
#include "drivers/interrupt_control.hh"
#include "drivers/system_reg.hh"
#include "util/fixed_vector.hh"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <exception>
#include <optional>

// prox's version of src/core_a7/async_thread_control.cc. As on MP1, a 2kHz timer interrupt runs the modules' async
// tasks, on two cores:
// - Core 0, which plays the audio. The audio's interrupt has a higher priority, so it preempts the tasks.
// - Core 1, which runs the GUI. The tasks interrupt it.
// Not on cores 2 and 3 (audio_cores.hh): they poll for the audio's commands, and a task would hold them up. So a task
// of a module that plays on core 0 runs on core 0, and the others' on core 1.
//
// The timer is each core's own: its generic timer (the EL1 physical timer, a PPI). Another core can't stop it, so
// pausing a core's tasks is a flag that its interrupt checks (the interrupt keeps running, and does nothing).

namespace MetaModule
{

namespace
{

constexpr int MAX_TASKS = 64;

FixedVector<Async::Task, MAX_TASKS> tasks;

// The cores that run tasks (0 and 1): the runners
constexpr unsigned NumRunners = 2;
constexpr uint32_t TaskRateHz = 2000;
constexpr uint32_t TimerPriority = 3; // below the audio's (conf/codec_sai_conf.hh)
constexpr auto TimerIRQn = NonSecurePhyTimer_IRQn;

std::array<std::atomic<bool>, NumRunners> is_paused{};
std::array<std::atomic<bool>, NumRunners> is_executing{};
std::array<std::atomic<bool>, NumRunners> is_killed{};
std::atomic<bool> isr_registered = false;
uint32_t period_ticks = 0;

// This core's runner, or NumRunners if it's not one
unsigned this_runner() {
	auto core = mdrivlib::get_core_id();
	return core < NumRunners ? unsigned(core) : NumRunners;
}

// The runner for the tasks of modules on a core of the patch player (0: core 0, 1 and 2: cores 2 and 3)
unsigned runner_for(uint32_t player_core) {
	return player_core == 0 ? 0 : 1;
}

std::optional<uint32_t> task_index(uint32_t id) {
	if (auto found = std::ranges::find(tasks, id, &Async::Task::id); found != tasks.end()) {
		return std::distance(tasks.begin(), found);
	} else {
		pr_warn("Cannot find task with id %u\n", (unsigned)id);
		return std::nullopt;
	}
}

void run_tasks(unsigned runner) {
	// (Executing is set before paused is read, and pause_module_threads() sets paused before is_any_thread_executing()
	// reads executing: so either the tasks don't run, or the pauser waits for them)
	is_executing[runner].store(true, std::memory_order_seq_cst);

	if (!is_paused[runner].load(std::memory_order_seq_cst)) {
		for (auto &task : tasks) {
			if (task.enabled && runner_for(task.core_id) == runner) {
				// Async tasks run in an IRQ handler: an exception (e.g. bad_alloc from a firmware allocation) must be
				// caught within this frame -- unwinding out of an interrupt is fatal.
				try {
					task.action();
				} catch (std::exception &e) {
					pr_err(
						"Async task (module id %u) threw: %s\n", task.module ? (unsigned)task.module->id : 0, e.what());
				} catch (...) {
					pr_err("Async task (module id %u) threw an exception\n",
						   task.module ? (unsigned)task.module->id : 0);
				}

				if (task.one_shot)
					task.enabled = false;
			}
			// Stop running tasks if another core sent a pause request while we were executing a task
			if (is_paused[runner].load(std::memory_order_seq_cst))
				break;
		}
	}

	is_executing[runner].store(false, std::memory_order_seq_cst);
}

void timer_isr() {
	auto runner = this_runner();
	if (runner >= NumRunners || is_killed[runner].load(std::memory_order_acquire)) {
		mdrivlib::write_cntp_ctl(0b10); // disabled, masked
		return;
	}

	run_tasks(runner);

	// The next run is a period from now, not from when this one started: a long task doesn't make them pile up.
	// (This also clears the timer's interrupt condition.)
	mdrivlib::set_cntp_tval_ticks(period_ticks);
}

} // namespace

std::optional<uint32_t> create_async_task(CoreProcessor *module) {
	if (auto id = tasks.push_back_for_overwrite(); id != tasks.max_size()) {
		tasks[id].module = module;
		tasks[id].enabled = false;
		tasks[id].core_id = 0;
		tasks[id].id = std::rand();
		return tasks[id].id;
	} else {
		pr_err("Maximum async tasks already created (%u) -- cannot add more\n", unsigned(tasks.max_size()));
		return std::nullopt;
	}
}

void destroy_async_task(uint32_t id) {
	if (auto idx = task_index(id)) {
		pr_trace("Erase task id %u (index %u)\n", (unsigned)id, (unsigned)(*idx));
		tasks.erase(*idx);
	}
}

// Call on cores 0 and 1 (core 0 first: it registers the interrupt's handler)
void start_module_threads() {
	auto runner = this_runner();
	if (runner >= NumRunners)
		return;
	pr_trace("Start module threads on core %u\n", runner);

	if (!isr_registered.exchange(true)) {
		period_ticks = mdrivlib::read_cntfreq() / TaskRateHz;
		mdrivlib::InterruptManager::register_isr(TimerIRQn, timer_isr);
	}
	is_killed[runner].store(false, std::memory_order_release);

	// (A PPI: its priority and enable are this core's, in its redistributor)
	mdrivlib::InterruptControl::disable_irq(TimerIRQn);
	mdrivlib::InterruptControl::set_irq_priority(TimerIRQn, TimerPriority, 0);
	mdrivlib::set_cntp_tval_ticks(period_ticks);
	mdrivlib::write_cntp_ctl(0b01); // enabled, unmasked
	mdrivlib::InterruptControl::enable_irq(TimerIRQn, mdrivlib::InterruptControl::LevelTriggered);
}

void pause_module_threads() {
	pause_module_threads(0);
	pause_module_threads(1);
}

bool is_any_thread_executing() {
	return std::ranges::any_of(is_executing, [](auto &e) { return e.load(std::memory_order_seq_cst); });
}

void pause_module_threads(unsigned core_id) {
	is_paused[core_id % NumRunners].store(true, std::memory_order_seq_cst);
}

void resume_module_threads() {
	resume_module_threads(0);
	resume_module_threads(1);
}

void resume_module_threads(unsigned core_id) {
	is_paused[core_id % NumRunners].store(false, std::memory_order_seq_cst);
}

void kill_module_threads() {
	for (auto &killed : is_killed)
		killed.store(true, std::memory_order_release);
	pause_module_threads();
}

void peg_task_to_core(uint32_t module_id, uint32_t core_id) {
	for (auto &task : tasks) {
		if (task.module && task.module->id == module_id) {
			pr_dbg("Peg task for module id %u: task id %u -> core %u\n", module_id, task.id, core_id);
			task.core_id = core_id;
		}
	}
}

Async::Task *get_task(unsigned id) {
	if (auto idx = task_index(id))
		return &tasks[*idx];
	else
		return nullptr;
}

} // namespace MetaModule
