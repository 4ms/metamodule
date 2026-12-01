// Plugins on the SD card, loaded the way the MetaModule's PluginFileLoader (src/dynload/plugin_loader.hh) loads
// one, with the firmware's own code: scan_volume() finds them, PluginLoadUntar unpacks them, DynLoader loads and
// relocates the .so. Without PluginFileLoader's state machine (its messages to the core with the filesystems)
// or its abort rescue: a plugin that crashes in init() crashes the player.
#include "plugins.hh"
// The firmware's filesystem headers first: the device header (which the SD driver includes) defines USB, which
// would clobber MetaModule::Volume::USB
#include "dynload/plugin_file_scan.hh"
#include "dynload/untar_contents.hh"
#include "fs/fatfs/fat_file_io.hh"
//
#include "CoreModules/elements/element_counter.hh"
#include "CoreModules/moduleFactory.hh"
#include "conf/ramdisk_conf.hh"
#include "dynload/dynloader.hh"
#include "dynload/loaded_plugin.hh"
#include "dynload/register_metadata.hh"
#include "fs/fatfs/ramdisk_ops.hh"
#include "platform.hh"
#include "sd_card.hh"
#include <algorithm>
#include <cstdio>

extern rack::plugin::Plugin *pluginInstance;

namespace Plugins
{

using namespace MetaModule;

namespace
{

LoadedPluginList loaded_plugins;
std::vector<std::string> brands; // the loaded plugins' brand slugs

// The RAM disk (MP1's size, 60MB): where a plugin's files other than its .so and json go
FatFileIO &ramdisk() {
	static RamDrive drive;
	static RamDiskOps ops{drive};
	static FatFileIO fileio{&ops, Volume::RamDisk};
	static bool formatted = false;
	if (!formatted) {
		formatted = fileio.format_disk();
		if (!formatted)
			printf("Couldn't format the RAM disk\n");
	}
	return fileio;
}

double ms_since(uint64_t t0) {
	return double(Platform::ticks() - t0) * 1000.0 / double(Platform::ticks_per_sec());
}

struct LoadInfo {
	Version sdk;
	unsigned num_files = 0;
	size_t code_bytes = 0;
};

// As PluginFileLoader: UntarPlugin, then ProcessingPlugin (and load_plugin()). Returns "", or the error.
std::string load(FatFileIO &sdcard, PluginFile &file, LoadInfo &info) {
	std::vector<uint8_t> buffer(file.file_size);
	if (sdcard.read_file(file.full_path, {(char *)buffer.data(), buffer.size()}) != file.file_size)
		return "Could not read the plugin file";

	// The .so and json files into buffers, the rest onto the RAM disk
	PluginLoadUntar contents{ramdisk()};
	auto [result, err] = contents.untar_contents(buffer, file);
	if (result != PluginFileLoaderState::Success)
		return err;
	buffer = {};

	auto &plugin = loaded_plugins.emplace_back();
	plugin.fileinfo = file;

	Plugin::Metadata metadata;
	if (contents.json_buffer.size())
		Plugin::parse_json(contents.json_buffer, &metadata);
	if (contents.mm_json_buffer.size())
		Plugin::parse_mm_json(contents.mm_json_buffer, &metadata);
	std::string fallback_name = file.plugin_name;
	if (metadata.brand_slug.length() == 0)
		metadata.brand_slug = fallback_name;
	plugin.rack_plugin.slug = metadata.brand_slug;
	plugin.rack_plugin.name = metadata.display_name.length() ? metadata.display_name : fallback_name;
	plugin.loaded_files = std::move(contents.files_copied_to_ramdisk);
	info.num_files = plugin.loaded_files.size();

	auto fail = [&](std::string const &message) {
		for (auto const &f : plugin.loaded_files)
			ramdisk().delete_file(f);
		ExidxRegistry::unregister_range(reinterpret_cast<uintptr_t>(plugin.code.data()));
		if (ModuleFactory::isRegisteredBrand(metadata.brand_slug))
			ModuleFactory::unregisterBrand(metadata.brand_slug);
		pluginInstance = nullptr;
		loaded_plugins.pop_back();
		return message;
	};

	DynLoader dynloader{contents.so_buffer, plugin.code};
	if (auto err_msg = dynloader.load(); err_msg != "")
		return fail(err_msg);
	info.code_bytes = plugin.code.size();

	auto plugin_sdk = dynloader.get_sdk_version();
	if (!plugin_sdk)
		return fail("No sdk_version(): the plugin's SDK is older than 0.15, or it's corrupted");
	info.sdk = *plugin_sdk;
	if (!sdk_version().can_host_version(*plugin_sdk))
		return fail("Plugin's SDK version doesn't match the firmware's");

	auto init = dynloader.find_init_func<void(rack::plugin::Plugin *)>();
	if (!init)
		return fail("No init function found");

	pluginInstance = &plugin.rack_plugin;
	try {
		init(&plugin.rack_plugin);
	} catch (std::exception &e) {
		return fail(std::string("init() threw: ") + e.what());
	} catch (...) {
		return fail("init() threw an exception");
	}
	plugin.fini_array = dynloader.fini_array();

	Plugin::register_metadata(metadata);
	brands.push_back(metadata.brand_slug);
	return "";
}

} // namespace

unsigned load_from_sd_card() {
	auto card = SDCard::mount();
	if (!card)
		return 0;

	// Where the MetaModule looks (src/dynload/plugin_file_finder.hh)
	PluginFileList files;
	scan_volume(*card, files, PluginDirName);
	scan_volume(*card, files, PluginUserDirName);
	scan_volume(*card, files, "/");
	std::ranges::sort(files, [](auto const &a, auto const &b) {
		return std::string_view{a.plugin_name} < std::string_view{b.plugin_name};
	});

	printf("Plugins on the SD card: %zu\n", files.size());
	unsigned num_loaded = 0;
	for (auto &file : files) {
		auto t0 = Platform::ticks();
		auto size_kB = unsigned(file.file_size / 1024);
		auto path = std::string{file.full_path};

		LoadInfo info;
		auto err = load(*card, file, info);
		if (err.size()) {
			printf("  %-40s %6u kB  FAILED: %s\n", path.c_str(), size_kB, err.c_str());
			continue;
		}
		num_loaded++;

		auto &plugin = loaded_plugins.back();
		auto num_modules = ModuleFactory::getAllModuleSlugs(plugin.rack_plugin.slug).size();
		printf("  %-40s %6u kB  %-14s SDK %u.%u.%u, %5u kB of code, %3zu modules, %3u files on the RAM disk: "
			   "%.0f ms\n",
			   path.c_str(),
			   size_kB,
			   plugin.rack_plugin.slug.c_str(),
			   unsigned(info.sdk.major),
			   unsigned(info.sdk.minor),
			   unsigned(info.sdk.revision),
			   unsigned(info.code_bytes / 1024),
			   num_modules,
			   info.num_files,
			   ms_since(t0));
	}

	if (num_loaded) {
		auto [free_kB, total_kB] = ramdisk().get_free_total_space_kb();
		printf("RAM disk: %d of %d MB used\n", int(total_kB - free_kB) / 1024, int(total_kB / 1024));
	}
	return num_loaded;
}

std::vector<Module> modules() {
	std::vector<Module> list;
	for (auto const &brand : brands) {
		for (auto slug : ModuleFactory::getAllModuleSlugs(brand)) {
			auto combined = brand + ":" + std::string(slug);
			auto counts = ElementCount::count(ModuleFactory::getModuleInfo(combined).elements);
			list.push_back({combined, unsigned(counts.num_inputs), unsigned(counts.num_outputs)});
		}
	}
	return list;
}

} // namespace Plugins
