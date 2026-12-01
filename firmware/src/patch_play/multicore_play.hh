#pragma once
#include "conf/patch_conf.hh"
#include "core_a7/smp_api.hh"
#include "drivers/smp.hh"
#include <array>
#include <span>

namespace MetaModule
{

// Core 0 plays parts[0] of the patch's modules, and signals the aux cores (1 to NumCores-1) to play theirs.
// MP1 and MP2 have one aux core. More (the i.MX8MN has up to 3) need mdrivlib's SMPThread to signal and
// join all of them, and SMPControl to have registers for their module lists (see module_list_reg()).
class MulticorePlayer {
public:
	static constexpr unsigned NumCores = mdrivlib::SMPControl::NumCores;

	// Tells each aux core which modules it plays: parts[core] is the list for that core
	template<size_t N, typename ModuleList>
	void assign_modules(std::array<ModuleList, N> const &parts) {
		static_assert(N == NumCores);

		if constexpr (NumCores == 2) {
			mdrivlib::SMPThread::init();
			mdrivlib::SMPControl::write(SMPRegister::NumModulesInPatch, parts[1].size());

			for (auto i = 2u; auto module_id : parts[1]) { // regs 2 and up are the module ids
				mdrivlib::SMPControl::write(i++, module_id);
			}
			mdrivlib::SMPControl::notify<SMPCommand::NewModuleList>();

		} else if constexpr (NumCores > 2) {
			mdrivlib::SMPThread::init();
			for (auto core = 1u; core < NumCores; core++) {
				auto reg = module_list_reg(core);
				mdrivlib::SMPControl::write(reg++, parts[core].size());
				for (auto module_id : parts[core])
					mdrivlib::SMPControl::write(reg++, module_id);
			}
			// Wait until they've all read their lists
			mdrivlib::SMPThread::split_with_command<SMPCommand::NewModuleList>();
			mdrivlib::SMPThread::join();
		}
	}

	// With more than one aux core: each one's module list is in the SMP registers starting here (the
	// number of modules, then their ids)
	static constexpr unsigned module_list_reg(unsigned core) {
		return 4 + (core - 1) * (MAX_MODULES_IN_PATCH + 1);
	}

	// An aux core calls this when it gets SMPCommand::NewModuleList (with more than one aux core)
	static void read_module_list(unsigned core, auto &module_ids) {
		module_ids.clear();
		auto reg = module_list_reg(core);
		auto num = mdrivlib::SMPControl::read(reg++);
		for (auto i = 0u; i < num && i < MAX_MODULES_IN_PATCH; i++)
			module_ids.push_back(mdrivlib::SMPControl::read(reg++));
	}

	void update_modules() {
		if constexpr (NumCores > 1) {
			mdrivlib::SMPThread::split_with_command<SMPCommand::PlayModuleList>();
		}
	}

	void process_cables() {
		if constexpr (NumCores > 1) {
			mdrivlib::SMPThread::split_with_command<SMPCommand::ProcessCables>();
		}
	}

	void refresh_patch_gui_elements() {
		mdrivlib::SMPControl::write(SMPRegister::RefreshPatchElements, 1);
		signal_gui_core();
	}

	void read_patch_gui_elements() {
		mdrivlib::SMPControl::write(SMPRegister::RefreshPatchElements, 0);
		signal_gui_core();
	}

	void join() {
		if constexpr (NumCores > 1) {
			mdrivlib::SMPThread::join();
		}
	}

private:
	// The GUI core reads the patch's GUI elements (text displays, MIDI feedback) for the GUI. On MP1 and MP2 that's
	// core 1, the aux core. On prox (A53s) it's core 1, which isn't an audio core: the aux cores are 2 and 3
	// (mdrivlib's MDRIVLIB_SMP_AUX_CORES, see core_a53/aux_core.cc).
	void signal_gui_core() {
#if defined(CORE_CA53)
		mdrivlib::SMPThread::split_with_command<SMPCommand::ReadPatchGuiElements>(mdrivlib::SMPControl::Core1);
#else
		if constexpr (NumCores > 1) {
			mdrivlib::SMPThread::split_with_command<SMPCommand::ReadPatchGuiElements>();
		}
#endif
	}
};

} // namespace MetaModule
