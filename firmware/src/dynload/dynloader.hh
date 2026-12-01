#pragma once
#include "CoreModules/dump.hh"
#include "debug.hh"
#include "drivers/cache.hh"
#if !defined(CORE_CA35) && !defined(CORE_CA53)
#include "conf/hsem_conf.hh"
#include "drivers/hsem.hh"
#endif
#include "dynload/code_buffer.hh"
#include "dynload/loaded_plugin.hh"
#include "elf_process/elf_file.hh"
#include "elf_process/elf_relocator.hh"
#include "exidx_registry.hh"
#include "host_sym_list.hh"
#include "keep-symbols.hh"
#include "memory/plugin_arena.hh"
#include "metamodule-plugin-sdk/version.hh"
#include "pr_dbg.hh"
#include <cstring>
#include <elf.h>
#include <span>
#include <string>
#include <vector>

namespace MetaModule
{

struct DynLoader {
	static inline bool kept_syms = false;

	DynLoader(std::span<uint8_t> elf_file_data, CodeBuffer &code_buffer)
		: elf{elf_file_data}
		, codeblock{code_buffer} {

		if (!kept_syms) {
			keep_symbols();
			kept_syms = true;
		}
		init_host_symbol_table();
	}

	std::string load() {
		if (elf.segments.size() == 0 || elf.sections.size() == 0 || elf.relocs.size() == 0) {
			pr_err("Not a valid elf file\n");
			return "Not a valid plugin file";
		}

		try {
			load_executable();
		} catch (std::bad_alloc &) {
			auto mb = (elf.load_size() + (1 << 20) - 1) >> 20;
			pr_err("Out of memory allocating plugin code buffer\n");
			return "Out of memory: plugin code needs " + std::to_string(mb) + " MB";
		}

		if (auto err_msg = process_relocs(); err_msg != "") {
			pr_err("Failed: %s\n", err_msg.c_str());
			return err_msg;
		}

		register_unwind_table();

		find_fini_array();

		init_globals();
		return "";
	}

	// Where the destructors are, for running them when the plugin is unloaded.
	// Valid after load()
	PluginFiniArray fini_array() const {
		return fini;
	}

	std::optional<Version> get_sdk_version() {
		auto sym = elf.find_dyn_symbol("_ZN10MetaModule11sdk_versionEv");
		if (!sym)
			sym = elf.find_symbol("_ZN10MetaModule11sdk_versionEv");
		if (!sym)
			sym = elf.find_dyn_symbol("sdk_version");
		if (!sym)
			sym = elf.find_symbol("sdk_version");
		if (!sym)
			return std::nullopt;

		auto func_address = sym->offset() + codeblock.data();

		auto version_func = *reinterpret_cast<Version (*)()>(func_address);

		auto plugin_sdk = version_func();

		pr_info("Plugin has version %d.%d.%d\n", plugin_sdk.major, plugin_sdk.minor, plugin_sdk.revision);

		return plugin_sdk;
	}

	template<typename PluginInitFunc>
	PluginInitFunc *find_init_func() {
		auto init_plugin_symbol = elf.find_dyn_symbol("_Z4initPN4rack6plugin6PluginE");
		if (!init_plugin_symbol) {
			pr_trace("No c++ init(rack::plugin::Plugin*) symbol found, trying init()\n");
			init_plugin_symbol = elf.find_dyn_symbol("init");
		}

		if (!init_plugin_symbol) {
			pr_trace("No init() dyn symbol found, trying non-dyn init(Plugin*)\n");
			init_plugin_symbol = elf.find_symbol("_Z4initPN4rack6plugin6PluginE");
		}

		if (!init_plugin_symbol) {
			pr_trace("No non-dyn init(Plugin*) symbol found, trying non-dyn init()\n");
			init_plugin_symbol = elf.find_symbol("init");
		}

		if (init_plugin_symbol) {
			auto load_address = init_plugin_symbol->offset() + codeblock.data();
			return reinterpret_cast<PluginInitFunc *>(load_address);
		} else {
			pr_err("Did not find init function\n");
			return nullptr;
		}
	}

private:
	void load_executable() {
		size_t load_size = elf.load_size();

		codeblock.clear();
		codeblock.resize(load_size);
		std::ranges::fill(codeblock, 0);

		pr_trace("Allocating %zu bytes for loading code at 0x%x\n", load_size, codeblock.begin());

		for (auto &seg : elf.segments) {
			if (seg.is_loadable()) {
				// The image is placed at codeblock.data() + vaddr, so objects are
				// only correctly aligned if the buffer's alignment covers the
				// segment's p_align. Load anyway, but leave a trail in the logs:
				// a plugin that later crashes on an alignment fault was warned
				// about here.
				if (seg.align() > CodeBufferAlignment) {
					pr_err("Plugin ELF segment requires align 0x%x but code buffer is aligned to 0x%x: "
						   "NEON or other over-aligned objects in the plugin may crash\n",
						   seg.align(),
						   CodeBufferAlignment);
				} else if (seg.align() < CodeBufferAlignment) {
					pr_info("Plugin ELF segment align only requires 0x%x but code buffer provides 0x%x\n",
							seg.align(),
							CodeBufferAlignment);
				}

				std::ranges::copy(seg, std::next(codeblock.begin(), seg.address()));

				pr_info("Loading segment with file offset 0x%x - 0x%x to %p - %p\n",
						seg.offset(),
						seg.offset() + seg.file_size(),
						std::next(codeblock.begin(), seg.address()),
						std::next(codeblock.begin(), seg.address() + seg.file_size()));
			}
		}

		// Flush codeblock from Data Cache to main memory, then
		// Invalidate any instructions in the Instruction cache, forcing the processor
		// to read the new code from main memory
		mdrivlib::SystemCache::clean_dcache_by_range(codeblock.data(), codeblock.size());
#if defined(CORE_CA35) || defined(CORE_CA53)
		// AArch64 (MP2, i.MX8MN): one instruction does all the cores
		mdrivlib::SystemCache::invalidate_icache_inner_shareable();
#else
		mdrivlib::SystemCache::invalidate_icache();
		HAL_Delay(10);
		mdrivlib::HWSemaphore<InvalidateICache>::lock();
		mdrivlib::HWSemaphore<InvalidateICache>::unlock();
		HAL_Delay(50);
#endif
	}

	void init_host_symbol_table() {
		if (hostsyms.size() == 0) {
			auto host_symbols = get_host_symbols();
			pr_trace("Found %zu host symbols in binary to export for plugins\n", host_symbols.size());

			hostsyms.insert(hostsyms.end(), host_symbols.begin(), host_symbols.end());

			// Route plugin allocations/frees to our dispatchers instead of the newlib functions
			for (auto &sym : hostsyms) {
				if (auto *redirect = PluginArena::allocator_redirect(sym.name))
					sym.address = reinterpret_cast<uintptr_t>(redirect);
			}

			// for (auto sym : hostsyms)
			// 	pr_dump("%.*s %08x\n", sym.name.size(), sym.name.data(), sym.address);
		}
	}

	void register_unwind_table() {
#if defined(METAMODULE_ELF64)
		// AArch64 (MP2): the plugin's .eh_frame, registered with the firmware's unwinder (see
		// mp2-stubs/dynload/exidx_registry.cc)
		if (auto sec = elf.try_find_section(".eh_frame")) {
			auto base = reinterpret_cast<uintptr_t>(codeblock.data());
			ExidxRegistry::register_range(base, base + codeblock.size(), base + sec->address(), 0);
			pr_trace("Registered plugin unwind table: %u bytes\n", unsigned(sec->size_bytes()));
			return;
		}
#endif

		// Make the plugin's unwind table visible to the host-side exidx
		// registry, so exceptions can unwind through the plugin's frames.
		// Plugins built without exceptions are silently skipped.
		if (auto sec = elf.try_find_section(".ARM.exidx")) {
			auto base = reinterpret_cast<uintptr_t>(codeblock.data());
			ExidxRegistry::register_range(base, base + codeblock.size(), base + sec->address(), sec->size_bytes() / 8);
			pr_trace("Registered plugin unwind table: %u entries\n", sec->size_bytes() / 8);
			return;
		}

		pr_trace("Plugin has no .ARM.exidx section (built without exceptions)\n");
	}

	std::string process_relocs() {
		ElfFile::Relocater relocator{codeblock.data(), hostsyms};

		for (auto reloc : elf.relocs) {
			if (!relocator.write(reloc)) {
				std::string err_msg;
				if (reloc.symbol_name().data() && reloc.symbol_name().size() > 0)
					err_msg = "Missing symbol: " + std::string(reloc.symbol_name());
				else
					err_msg = "Unknown relocation entry";
				return err_msg;
			}
		}

		return "";
	}

	void init_globals() {
		auto initarray_section = elf.find_section(".init_array");
		if (!initarray_section) {
			pr_err("Could not find .init_array section\n");
			return;
		}

		if (!initarray_section->is_init_array()) {
			pr_err(".init_array section is not an INITARRAY type\n");
		}

		using ctor_func_t = void (*)();

		if constexpr (ElfFile::ElfClass64) {
			// RELA (AArch64): the in-file .init_array holds zeros -- the real entries
			// were written into the loaded image by R_AARCH64_RELATIVE relocations and
			// are already absolute addresses.
			auto ctors = std::span<ctor_func_t>(
				reinterpret_cast<ctor_func_t *>(codeblock.data() + initarray_section->address()),
				initarray_section->num_entries());

			for (auto ctor : ctors) {
				pr_trace("Calling ctor %p\n", ctor);
				ctor();
			}
		} else {
			// REL (ARM32): the in-file entries hold the unrelocated vaddr; add the load base.
			auto ctors =
				std::span<ctor_func_t>((ctor_func_t *)initarray_section->begin(), initarray_section->num_entries());

			for (auto ctor : ctors) {
				auto addr = reinterpret_cast<uintptr_t>(ctor);
				ctor = reinterpret_cast<ctor_func_t>(addr + codeblock.data());
				pr_trace("Calling ctor %p\n", ctor);
				ctor();
			}
		}
	}

	void find_fini_array() {
		// Save the fini_array in `fini`, if it exists
		if (auto sec = elf.try_find_section(".fini_array")) {
			if (!sec->is_fini_array()) {
				pr_err(".fini_array section is not a FINIARRAY type\n");
				return;
			}
			if (sec->address() + sec->size_bytes() > codeblock.size()) {
				pr_err(".fini_array section is outside the loaded image\n");
				return;
			}
			fini = {uint32_t(sec->address()), uint32_t(sec->num_entries())};
			pr_trace("Plugin has %u entries in .fini_array\n", fini.count);
			return;
		}

		// Not found: not an error
		pr_trace("Plugin has no .fini_array section\n");
	}

private:
	ElfFile::Elf elf;
	CodeBuffer &codeblock;
	PluginFiniArray fini{};

	static std::vector<ElfFile::HostSymbol> hostsyms;
};

} // namespace MetaModule
