#pragma once
// Plugins on the SD card (plugins.cc)
#include <string>
#include <vector>

namespace Plugins
{

// Loads the plugins on the SD card, as the MetaModule (MP2) does: the .mm2plugin files in /metamodule-plugins,
// /user-plugins and the root of its FAT partition. Each one's .so is loaded by the firmware's DynLoader (its
// symbols resolved with the player's .symlist table), its other files go on the RAM disk, and then its init()
// registers its modules. Prints what it does. Returns the number loaded.
unsigned load_from_sd_card();

struct Module {
	std::string slug; // "Brand:Module"
	unsigned num_inputs;
	unsigned num_outputs;
};

// The modules the loaded plugins registered
std::vector<Module> modules();

} // namespace Plugins
