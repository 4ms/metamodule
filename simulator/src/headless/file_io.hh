#pragma once
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

namespace MetaModule::Headless
{

struct FileIO {

	// Reads a file on the host: an absolute path, or relative to the working dir.
	// Returns an empty string if the file can't be read.
	static std::string read_file(std::string_view filename) {
		std::ifstream ifs{std::string{filename}, std::ios::in | std::ios::binary};
		if (!ifs.is_open())
			return {};

		std::ostringstream contents;
		contents << ifs.rdbuf();
		return std::move(contents).str();
	}
};

}; // namespace MetaModule::Headless
