#pragma once
#include <array>
#include <cstddef>
#include <string_view>

namespace MetaModule
{

// Words of a console command line, split at spaces. Text in double quotes is
// one word, so a path with spaces is quoted: load "usb:/My Patch.yml"
// The views point into the line passed to split().
struct ConsoleArgs {
	static constexpr size_t MaxArgs = 4;

	std::array<std::string_view, MaxArgs> v{};
	size_t count = 0; // more than MaxArgs: counted, but not stored
	bool unterminated_quote = false;

	static ConsoleArgs split(std::string_view line) {
		ConsoleArgs args;
		size_t i = 0;
		while (i < line.size()) {
			if (line[i] == ' ') {
				i++;
				continue;
			}

			size_t start = i;
			size_t end;
			if (line[i] == '"') {
				start = ++i;
				end = line.find('"', start);
				if (end == std::string_view::npos) {
					args.unterminated_quote = true;
					end = line.size();
				}
				i = end + 1;
			} else {
				end = line.find(' ', start);
				if (end == std::string_view::npos)
					end = line.size();
				i = end;
			}

			if (args.count < MaxArgs)
				args.v[args.count] = line.substr(start, end - start);
			args.count++;
		}
		return args;
	}
};

} // namespace MetaModule
