#pragma once

#include "dynload/code_buffer.hh"
#include "dynload/plugin_file_list.hh"
#include "plugin/Plugin.hpp"
#include <cstdint>
#include <list>
#include <vector>

namespace MetaModule
{

// Location of the plugin's .fini_array within its code buffer.
// The entries there are relocated (absolute) destructor pointers.
struct PluginFiniArray {
	uint32_t offset = 0;
	uint32_t count = 0;
};

struct LoadedPlugin {
	// Declared first so it's destroyed last: ~Plugin deletes the plugin's Models,
	// whose destructors and vtables are in this code.
	CodeBuffer code;

	PluginFile fileinfo;
	rack::plugin::Plugin rack_plugin;
	std::vector<std::string> loaded_files;
	PluginFiniArray fini_array;
};

using LoadedPluginList = std::list<LoadedPlugin>;

} // namespace MetaModule
