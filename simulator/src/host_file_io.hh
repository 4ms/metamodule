#pragma once
#include "fs/dir_entry_kind.hh"
#include "fs/volumes.hh"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <string_view>

struct HostFileIO {
	using Volume = MetaModule::Volume;
	const Volume _vol;
	std::filesystem::path _root_dir;

	HostFileIO(Volume vol_id, std::string_view root_dir)
		: _vol{vol_id} {
		_root_dir = std::filesystem::absolute(root_dir);
	}

	bool foreach_file_with_ext(const std::string_view extension, auto action) {
		namespace fs = std::filesystem;

		std::cout << "Scanning " << _root_dir << " for " << extension << " files...\n";

		try {
			for (const auto &entry : fs::directory_iterator(_root_dir)) {
				auto fn = entry.path();
				if (fn.extension() == fs::path(extension)) {
					auto timestamp = convert_timestamp(fn.string());
					auto sz = (uint32_t)fs::file_size(fn);
					action(fn.string().c_str(), timestamp, sz);
				}
			}
		} catch (const fs::filesystem_error &e) {
			std::cout << "Error: " << e.what() << std::endl;
			return false;
		}

		return true;
	}

	// Returns false if dir cannot be opened
	bool foreach_dir_entry(const std::string_view path, auto action) {
		namespace fs = std::filesystem;

		auto full_path = normalize_path(path);

		// std::cout << "HostFileIO: foreach_dir_entry() in " << full_path << "\n";

		try {
			for (const auto &entry : fs::directory_iterator(full_path)) {
				auto fn = entry.path();
				auto entry_type = (entry.is_directory()) ? DirEntryKind::Dir : DirEntryKind::File;

				auto timestamp = convert_timestamp(fn.string());

				auto sz = entry.is_directory() ? 0 : (uint32_t)fs::file_size(fn);
				std::string name = fn.filename().string();

				action(std::string_view{name}, (uint32_t)timestamp, (uint32_t)sz, entry_type);
			}
		} catch (const fs::filesystem_error &e) {
			std::cout << "Error: " << e.what() << std::endl;
			return false;
		}

		return true;
	}

	uint64_t read_file(const std::string_view filename, std::span<char> buffer, size_t offset = 0) {
		auto filepath = normalize_path(filename);

		// std::cout << "HostFileIO: read " << filepath << "\n";

		std::ifstream ifs(filepath, std::ios::in);
		uint64_t sz = 0;
		if (ifs.is_open()) {
			// Find file size
			ifs.seekg(0, std::ios::end);
			sz = ifs.tellg();

			ifs.seekg(offset, std::ios::beg);
			sz -= offset;

			ifs.read(buffer.data(), buffer.size_bytes());
			ifs.close();
		}
		return sz;
	}

	bool update_or_create_file(const std::string_view filename, const std::span<const char> buffer) {
		auto filepath = normalize_path(filename);

		// std::cout << "HostFileIO: write " << filepath << "\n";

		auto ofs = std::ofstream{filepath, std::ios::out};
		uint64_t sz = 0;
		if (ofs.is_open()) {
			ofs.write(buffer.data(), buffer.size_bytes());
			ofs.close();
			sz = buffer.size_bytes();
		}
		return sz;
	}

	bool delete_file(std::string_view filename) {
		auto filepath = normalize_path(filename);

		// std::cout << "HostFileIO: delete " << filepath << "\n";

		std::error_code ec;
		return std::filesystem::remove(filepath, ec);
	}

	uint64_t get_file_size(std::string_view filename) {
		auto filepath = normalize_path(filename);

		// std::cout << "HostFileIO: get file size " << filepath << "\n";

		std::ifstream ifs(filepath, std::ios::in);
		uint64_t sz = 0;
		if (ifs.is_open()) {
			// Find file size
			ifs.seekg(0, std::ios::end);
			sz = ifs.tellg();
			ifs.close();
		}
		return sz;
	}

	uint32_t get_file_timestamp(std::string_view filename) {
		auto filepath = normalize_path(filename);

		// std::cout << "HostFileIO: get file timestamp " << filepath << "\n";

		return convert_timestamp(filepath);
	}

	void set_file_timestamp(std::string_view filename, uint32_t timestamp) {
		//TODO?
	}

	// converts native filesystem timestamp to MM 32-bit timestamp. Returns 0 if the file doesn't exist.
	uint32_t convert_timestamp(std::filesystem::path const &filepath) {
		std::error_code ec;
		auto tm = std::filesystem::last_write_time(filepath, ec);
		if (ec)
			return 0;

		// returns unix timestamp (seconds since 1/1/1970)
		return std::chrono::duration_cast<std::chrono::seconds>(tm.time_since_epoch()).count();
	}

	// Paths are relative to the volume's root dir, with or without a leading "/".
	// This doesn't change the process's working dir: that would make a missing root
	// dir throw, and other relative paths (e.g. --screenshot) resolve into the volume.
	std::filesystem::path normalize_path(std::string_view filename) {
		while (filename.starts_with("/"))
			filename.remove_prefix(1);

		return _root_dir / filename;
	}

	std::string_view volname() {
		return "Host";
	}

	Volume vol_id() {
		return _vol;
	}

	bool is_mounted() {
		return true;
	}
};
