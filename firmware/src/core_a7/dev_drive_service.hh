#pragma once
#include "console/concurrent_buffer.hh"
#include "core_intercom/shared_memory.hh"
#include "drivers/stm32xx.h"
#include "dynload/plugin_manager.hh"
#include "fs/dev_drive.hh"
#include "gui/notify/queue.hh"
#include "patch_play/patch_playloader.hh"
#include "pr_dbg.hh"
#include "result_t.hh"
#include <cstdio>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace MetaModule
{

// Aux core monitor for eject events on the developer drive.
// Checks for .mmplugin files and installs them, then plays a .yml patch file
// if there is one. Also runs the commands typed on the console.
class DevDriveService {
public:
	// Parses the patch file contents and starts playing it (the name is its filename)
	using PlayPatchFunc = std::function<Result(std::span<char> file_data, std::string_view name)>;
	// Opens the patch file at a path such as sdc:/MyPatch.yml and plays it
	using LoadPatchFunc = std::function<Result(std::string_view path)>;

	DevDriveService(DevDrive &drive,
					PluginManager &plugin_manager,
					PatchPlayLoader &play_loader,
					NotificationQueue &notify_queue,
					DevDriveBlock &dev_drive_msgs,
					std::function<void()> release_gui_plugin_objects,
					PlayPatchFunc play_patch,
					LoadPatchFunc load_patch)
		: drive_{drive}
		, plugin_manager_{plugin_manager}
		, play_loader_{play_loader}
		, notify_queue_{notify_queue}
		, dev_block{dev_drive_msgs}
		, release_gui_plugin_objects_{std::move(release_gui_plugin_objects)}
		, play_patch_{std::move(play_patch)}
		, load_patch_{std::move(load_patch)} {
	}

	uint32_t retries = 10;

	void process(bool should_enable) {
		process_cpu_load();

		// An install already under way owns the drive until it finishes
		if (installing_) {
			process_install();
			return;
		}

		if (!should_enable) {
			retries = 10;
			if (drive_.is_enabled()) {
				// First, tell M4 to stop serving the drive
				dev_block.withdraw();
				// Free the drive's memory
				drive_.disable();
			}
			poll_command();
			return;
		}

		if (should_enable && !drive_.is_enabled() && retries) {
			if (reformat() != DevDriveStatus::Ok)
				retries--;
		}

		if (!drive_.is_enabled()) {
			poll_command();
			return;
		}

		// The M4 bumps this each host eject
		auto count = dev_block.eject_count.load(std::memory_order_acquire);
		if (count != last_eject_count_) {
			last_eject_count_ = count;
			pr_info("DevDrive: host ejected\n");
			host_ejected_ = true;
			scan_and_install(dev_block);
			return;
		}

		poll_command();
	}

private:
	// Handles a new console command, if the M4 sent one, and reports it finished
	void poll_command() {
		// M4 bumps this once per console command
		auto cmd_count = dev_block.command_count.load(std::memory_order_acquire);
		if (cmd_count == last_command_count_)
			return;
		last_command_count_ = cmd_count;

		auto cmd = (DevDriveCommand)dev_block.command.load(std::memory_order_relaxed);

		handle_command(dev_block, cmd);

		// An install finishes over several passes: report it when the queue is done.
		// So does a CPU load measurement.
		if (installing_)
			finish_after_install_ = cmd_count;
		else if (cpu_measure_)
			cpu_measure_->command_count = cmd_count;
		else
			finish_command(cmd_count);
	}

	// The command's output must be in the console buffer before the M4 sees it
	// finished, so it can send it before the prompt
	void finish_command(uint32_t count) {
		fflush(stdout);
		ConcurrentBuffer::barrier(); // the M4 needs a full-system barrier to see it
		dev_block.finish_command(count);
	}

	void handle_command(DevDriveBlock &block, DevDriveCommand cmd) {
		if (needs_drive(cmd) && !drive_.is_enabled()) {
			printf("Developer drive: disabled\n");
			return;
		}

		switch (cmd) {
			case DevDriveCommand::Install:
				host_ejected_ = false;
				block.present.store(0, std::memory_order_release);
				printf("Installing from the developer drive\n");
				scan_and_install(block);
				break;

			case DevDriveCommand::Eject:
				block.present.store(0, std::memory_order_release);
				printf("Developer drive removed\n");
				break;

			case DevDriveCommand::Mount:
				put_medium_back(block);
				printf("Developer drive restored\n");
				break;

			case DevDriveCommand::Status:
				report_status(block);
				break;

			case DevDriveCommand::LoadPatch:
				// A copy: the M4 may overwrite the argument while the patch loads
				load_patch(std::string{block.argument()});
				break;

			case DevDriveCommand::CpuLoad:
				start_cpu_load();
				break;

			case DevDriveCommand::None:
				break;
		}
	}

	// The per-module measurement costs a few percent CPU, so it is turned on only
	// for the time of the command
	void start_cpu_load() {
		bool was_detailed = play_loader_.is_live_load_detailed();
		play_loader_.set_live_load_detail(true);
		cpu_measure_ = CpuMeasure{
			.start_ms = HAL_GetTick(), .was_detailed = was_detailed, .start = play_loader_.get_live_load_totals()};
	}

	void process_cpu_load() {
		if (!cpu_measure_ || HAL_GetTick() - cpu_measure_->start_ms < CpuMeasureMs)
			return;

		report_cpu_load(cpu_measure_->start, play_loader_.get_live_load_totals());

		play_loader_.set_live_load_detail(cpu_measure_->was_detailed);
		finish_command(cpu_measure_->command_count);
		cpu_measure_.reset();
	}

	// Average over the measurement, in percent of the audio block period, as on
	// the Load Balance page
	void report_cpu_load(LiveLoadMeter::Totals const &start, LiveLoadMeter::Totals const &end) {
		auto num_modules = play_loader_.num_modules();
		auto load = LiveLoadMeter::average(start, end, num_modules);
		if (!load.valid) {
			printf("No patch is playing\n");
			return;
		}

		printf("CPU load, %% of the audio block, average of %u blocks:\n", unsigned(end.blocks - start.blocks));

		std::pair<char const *, unsigned> const parts[] = {
			{"core 1 modules", load.core_modules[0]},
			{"cables", load.cables},
			{"core 2 modules", load.core_modules[1]},
			{"cables", load.core2_cables},
			{"sync", load.sync + load.sync2},
			{"mappings", load.mappings},
			{"midi", load.midi},
			{"overhead", load.overhead},
		};
		printf(" ");
		for (auto [name, tenths] : parts)
			printf(" %s: %u.%u", name, tenths / 10u, tenths % 10u);
		printf("\n");

		for (unsigned id = 1; id < num_modules && id < load.modules.size(); id++) {
			auto slug = play_loader_.module_slug(id);
			auto core = play_loader_.core_of_module(id);
			auto tenths = load.modules[id];
			printf("  %2u %-28.*s core %c %3u.%u\n",
				   id,
				   (int)slug.size(),
				   slug.data(),
				   core ? char('1' + *core) : '-',
				   tenths / 10u,
				   tenths % 10u);
		}
	}

	static bool needs_drive(DevDriveCommand cmd) {
		using enum DevDriveCommand;
		return cmd == Install || cmd == Eject || cmd == Mount;
	}

	// Returns once the patch is opened: it starts playing a moment later.
	void load_patch(std::string const &path) {
		if (auto result = load_patch_(path); result.success)
			printf("Loading %s\n", path.c_str());
		else
			printf("Could not load %s: %s\n", path.c_str(), result.error_string.c_str());
	}

	void report_status(DevDriveBlock &block) {
		printf("Developer drive: %s, medium %s\n",
			   drive_.is_enabled() ? "enabled" : "disabled",
			   block.is_present() ? "present" : "removed");

		if (!drive_.is_enabled())
			return;

		auto print_file = [](std::string_view name, uint32_t, uint32_t size) {
			printf("  %.*s (%u bytes)\n", (int)name.size(), name.data(), (unsigned)size);
		};
		drive_.files().foreach_file_with_ext(".mmplugin", print_file);
		drive_.files().foreach_file_with_ext(".yml", print_file);
	}

	void scan_and_install(DevDriveBlock &block) {
		drive_.take_from_host();

		if (!drive_.files().mount_disk()) {
			pr_err("DevDrive: could not mount after eject\n");
			notify_queue_.put(
				{"Developer drive is unreadable and will be reformatted", Notification::Priority::Error, 3000});
			reformat();
			return;
		}

		auto plugins = find_plugins();
		patch_file_ = find_patch();

		if (plugins.empty()) {
			pr_info("DevDrive: no .mmplugin files in the root directory\n");
			play_patch_from_drive();
			put_medium_back(block);
			return;
		}

		for (auto const &name : plugins)
			pr_info("DevDrive: found plugin %s\n", name.c_str());

		queue_ = std::move(plugins);
		installing_ = true;
		start_next_install();
	}

	// One install at a time, one step per main-loop pass, so the GUI keeps
	// running while a plugin is unpacked and linked.
	void process_install() {
		auto status = plugin_manager_.process_loading();

		if (!plugin_manager_.is_idle())
			return;

		using enum PluginFileLoaderState;

		if (status.state == Success) {
			pr_info("DevDrive: installed %s\n", current_.c_str());

			// Remove it so the next eject does not install it again
			drive_.files().delete_file(current_);

			notify_queue_.put({"Installed " + current_, Notification::Priority::Status, 3000});

		} else {
			auto why = status.error_message.empty() ? ("loader stopped in state " + std::to_string((int)status.state)) :
													  status.error_message;
			pr_err("DevDrive: could not install %s: %s\n", current_.c_str(), why.c_str());
			notify_queue_.put({"Could not install " + current_ + "\n" + why, Notification::Priority::Error, 4000});
		}

		start_next_install();
	}

	void start_next_install() {
		if (queue_.empty()) {
			installing_ = false;
			current_.clear();

			// After the plugins, so the patch can use them
			play_patch_from_drive();

			put_medium_back(dev_block);

			if (finish_after_install_) {
				finish_command(*finish_after_install_);
				finish_after_install_.reset();
			}
			return;
		}

		current_ = queue_.front();
		queue_.erase(queue_.begin());

		pr_info("DevDrive: installing %s\n", current_.c_str());

		auto name = PluginManager::plugin_name_of(current_);
		if (plugin_manager_.is_plugin_loaded(name)) {
			pr_info("DevDrive: unloading %.*s first\n", (int)name.size(), name.data());

			// The GUI may hold objects created by the plugin (e.g. ModuleView's context menu):
			// they must be destroyed while the plugin code is still loaded
			if (play_loader_.playing_patch_uses_brand(name) && release_gui_plugin_objects_)
				release_gui_plugin_objects_();

			play_loader_.prepare_patch_for_plugin_change(name);
			plugin_manager_.unload_plugin(name);
		}

		if (!plugin_manager_.start_local_install(drive_.files(), current_)) {
			pr_err("DevDrive: could not start installing %s\n", current_.c_str());
			notify_queue_.put({"Could not install " + current_, Notification::Priority::Error, 3000});
			start_next_install();
		}
	}

	std::vector<std::string> find_plugins() {
		std::vector<std::string> found;

		drive_.files().foreach_file_with_ext(".mmplugin", [&found](std::string_view name, uint32_t, uint32_t size) {
			if (name.starts_with("."))
				return;
			if (size == 0)
				return;

			found.emplace_back(name);
		});

		return found;
	}

	// The patch file to play, or empty if there is none.
	std::string find_patch() {
		std::vector<std::string> found;

		drive_.files().foreach_file_with_ext(".yml", [&found](std::string_view name, uint32_t, uint32_t size) {
			if (name.starts_with("."))
				return;
			if (size == 0)
				return;

			found.emplace_back(name);
		});

		if (found.empty())
			return {};

		if (found.size() > 1) {
			printf("Warning: developer drive has %u patch files, only playing %s\n",
				   (unsigned)found.size(),
				   found.front().c_str());
		}

		return found.front();
	}

	// Plays the patch file found by scan_and_install(), if any. Must be called
	// while the drive is taken from the host.
	void play_patch_from_drive() {
		if (patch_file_.empty())
			return;

		auto name = std::move(patch_file_);
		patch_file_.clear();

		auto &files = drive_.files();
		std::vector<char> data(files.get_file_size(name));
		auto bytes_read = files.read_file(name, data);

		// Remove it so the next eject does not play it again
		files.delete_file(name);

		if (data.empty() || bytes_read != data.size()) {
			pr_err("DevDrive: could not read patch %s\n", name.c_str());
			notify_queue_.put({"Could not read " + name, Notification::Priority::Error, 3000});
			return;
		}

		pr_info("DevDrive: playing patch %s\n", name.c_str());

		if (auto result = play_patch_(data, name); !result.success) {
			pr_err("DevDrive: could not play %s: %s\n", name.c_str(), result.error_string.c_str());
			notify_queue_.put(
				{"Could not play " + name + "\n" + result.error_string, Notification::Priority::Error, 4000});
		}
	}

	void put_medium_back(DevDriveBlock &block) {
		drive_.hand_to_host();
		block.present.store(1, std::memory_order_release);

		if (host_ejected_) {
			// A host that ejected the drive has stopped talking to it.
			// The device has to leave the bus and come back by re-enumerating
			// to get the computer to see it again.
			host_ejected_ = false;
			pr_info("DevDrive: medium restored, re-enumerating so the host sees it\n");
			block.request_reenumerate();
		} else {
			pr_info("DevDrive: medium restored\n");
		}
	}

public:
	DevDriveStatus reformat() {
		drive_.disable();
		auto status = drive_.enable();
		if (status == DevDriveStatus::Ok) {
			drive_.hand_to_host();
			auto mem = drive_.memory();
			dev_block.publish(reinterpret_cast<uint32_t>(mem.data()), mem.size());
		}
		return status;
	}

private:
	DevDrive &drive_;
	PluginManager &plugin_manager_;
	PatchPlayLoader &play_loader_;
	NotificationQueue &notify_queue_;
	DevDriveBlock &dev_block;
	std::function<void()> release_gui_plugin_objects_;
	PlayPatchFunc play_patch_;
	LoadPatchFunc load_patch_;
	uint32_t last_eject_count_ = 0;
	uint32_t last_command_count_ = 0;
	std::optional<uint32_t> finish_after_install_{};

	struct CpuMeasure {
		uint32_t start_ms{};
		bool was_detailed{};
		LiveLoadMeter::Totals start{};
		uint32_t command_count{};
	};
	std::optional<CpuMeasure> cpu_measure_{};

	// Long enough to average over many blocks at any block size (93 blocks of
	// 512 at 48kHz, 3000 of 16), short enough to wait for at the console
	static constexpr uint32_t CpuMeasureMs = 1000;

	bool host_ejected_ = false;

	std::vector<std::string> queue_;
	std::string current_;
	std::string patch_file_;
	bool installing_ = false;
};

} // namespace MetaModule
