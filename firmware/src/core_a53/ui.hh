#pragma once
#include "console_keys.hh"
#include "delay.hh"
#include "dynload/plugin_manager.hh"
#include "dynload/preload_plugins.hh"
#include "gui/elements/screensaver.hh"
#include "gui/notify/queue.hh"
#include "gui/pages/page_manager.hh"
#include "lvgl_display.hh"
#include "params/metaparams.hh"
#include "params/params_state.hh"
#include "patch_file/file_storage_proxy.hh"
#include "patch_play/patch_playloader.hh"
#include "sync_params.hh"
#include "thorvg.h"
#include "user_settings/settings_file.hh"
#include <algorithm>
#include <atomic>
#include <string_view>

namespace MetaModule
{

// prox's (the same as MP2's core_a35/ui.hh) version of MP1's Ui (gui/ui.hh): the GUI pages and their state.
// No USB or jack sense monitors yet. Input is from the controls (via the audio stream
// and sync_params), and the serial console keys (console_keys.hh).
class Ui {
	SyncParams &sync_params;
	PatchPlayLoader &patch_playloader;

	NotificationQueue notify_queue;
	ParamsMidiState params;
	MetaParams metaparams;
	UserSettings settings;
	Screensaver screensaver{settings.screensaver};
	PageManager page_manager;
	ConsoleKeys keys;

public:
	Ui(LvglDisplay &display,
	   SyncParams &sync_params,
	   PatchPlayLoader &patch_playloader,
	   FileStorageProxy &patch_storage,
	   OpenPatchManager &open_patch_manager,
	   PatchModQueue &patch_mod_queue,
	   PluginManager &plugin_manager,
	   FatFileIO &ramdisk)
		: sync_params{sync_params}
		, patch_playloader{patch_playloader}
		, page_manager{patch_storage,
					   open_patch_manager,
					   patch_playloader,
					   params,
					   metaparams,
					   notify_queue,
					   patch_mod_queue,
					   plugin_manager,
					   settings,
					   screensaver,
					   ramdisk} {
		params.clear();
		metaparams.clear();

		display.connect_input(metaparams, screensaver);
		Gui::init_lvgl_styles();

		if (!Settings::read_settings(patch_storage, &settings, Volume::NorFlash)) {
			pr_err("Could not read settings file: running with defaults, leaving the file alone\n");
			settings = UserSettings{};
		}

		patch_playloader.connect_user_settings(&settings);
		patch_playloader.connect_notification_queue(&notify_queue);

		patch_playloader.request_new_audio_settings(
			settings.audio.sample_rate, settings.audio.block_size, settings.audio.max_overrun_retries);

		patch_playloader.update_param_catchup_mode();

		tvg::Initializer::init(0, tvg::CanvasEngine::Sw);
	}

	// Loads the plugins set to load at startup (Settings > Plugins), showing progress on the main menu.
	// Same as MP1's Ui::preload_plugins (gui/ui.hh)
	void preload_plugins(PluginManager &plugin_manager) {
		lv_show(ui_MainMenuNowPlayingPanel);
		lv_show(ui_MainMenuNowPlaying);

		if (settings.plugin_preload.slugs.size())
			delay_ms(600); //allow time for ???

		// Put known large allocators to the front
		std::ranges::partition(settings.plugin_preload.slugs, [](auto const &s) {
			return s == "UnfilteredVolume1" || s == "4ms-ROMplers" || s == "MADZINE";
		});

		auto preloader = PreLoader{plugin_manager, settings.plugin_preload.slugs};

		while (true) {
			auto status = preloader.process();

			if (status.state == PreLoader::State::Error) {
				notify_queue.put({status.message, Notification::Priority::Error, 2000});
				break;

			} else if (status.state == PreLoader::State::Warning) {
				notify_queue.put({status.message, Notification::Priority::Error, 2000});

			} else if (status.state == PreLoader::State::Done) {
				break;

			} else {
				if (status.message.length()) {
					lv_label_set_text(ui_MainMenuNowPlaying, status.message.c_str());
				}
			}

			update_screen();
			page_manager.handle_notifications();
		}

		lv_label_set_text(ui_MainMenuNowPlaying, "");
	}

	void start() {
		page_manager.init();

		if (settings.load_initial_patch) {
			pr_dbg("Loading initial patch '%s' on vol %u\n",
				   settings.initial_patch_name.c_str(),
				   settings.initial_patch_vol);
			patch_playloader.load_initial_patch(settings.initial_patch_name, settings.initial_patch_vol);
		}
	}

	void update() {
		keys.poll();
		if (auto cmd = keys.take_command())
			run_console_command(*cmd);

		update_screen();

		auto now = lv_tick_get();
		if (now - last_page_update_tm >= 16) {
			last_page_update_tm = now;
			page_update_task();
		}
	}

	void notify_error(std::string const &message) {
		notify_queue.put({message, Notification::Priority::Error, 2000});
	}

	UserSettings &get_settings() {
		return settings;
	}

	NotificationQueue &get_notify_queue() {
		return notify_queue;
	}

	// For the developer drive (core_a7/dev_drive_service.hh), same as MP1's Ui
	void release_plugin_objects() {
		page_manager.leave_patch_pages();
	}

	Result play_patch_file(std::span<char> file_data, std::string_view filename) {
		return page_manager.play_patch_file(file_data, filename);
	}

	// For core 1's AuxPlayer (core_a7/aux_core_player.hh), same as MP1's Ui
	TextDisplayWatcher &displays() {
		return params.text_displays;
	}

	bool midi_feedback_enabled() const {
		return settings.midi.midi_feedback == MidiSettings::MidiFeedback::Enabled;
	}

	// Set by AuxPlayer when it has read the watched text displays, cleared after each page update
	std::atomic<bool> new_patch_data = false;

private:
	// Console commands (console_keys.hh: ':' then the command, then Enter). For bring-up without a screen.
	void run_console_command(std::string_view cmd) {
		while (cmd.size() && cmd.front() == ' ')
			cmd.remove_prefix(1);
		while (cmd.size() && cmd.back() == ' ')
			cmd.remove_suffix(1);

		if (cmd.starts_with("load ")) {
			auto path = cmd.substr(5);
			while (path.size() && path.front() == ' ')
				path.remove_prefix(1);

			// A volume is required (split_volume() would take the RAM disk)
			bool has_volume = std::ranges::any_of(volume_labels, [&](auto &label) { return path.starts_with(label.first); });
			if (!has_volume) {
				printf("load: start the path with its volume: usb:, sdc:, or nor:\n");
				return;
			}
			printf("Loading %.*s\n", int(path.size()), path.data());
			page_manager.load_patch(path);

		} else if (cmd == "help" || cmd == "?" || cmd.empty()) {
			printf("Commands (type ':' first, then Enter):\n"
				   "  load <vol>:<path>  open and play a patch, e.g. :load usb:dir/patch.yml (vol: usb, sdc, nor)\n"
				   "The M7 lists each volume's patches when it scans them.\n");

		} else {
			printf("Unknown command '%.*s' (:help for the list)\n", int(cmd.size()), cmd.data());
		}
	}

	uint32_t last_page_update_tm = 0;
	uint32_t last_lv_update_tm = 0;

	void update_screen() {
		auto now = lv_tick_get();
		if (now - last_lv_update_tm >= 2) {
			last_lv_update_tm = now;
			lv_timer_handler();
		}
	}

	// Same as MP1, minus the USB and jack sense monitors
	void page_update_task() {
		// Clear all accumulated knob change events
		for (auto &knob : params.knobs)
			knob.changed = false;

		sync_params.read_sync(params, metaparams);
		keys.update(metaparams);

		page_manager.update_current_page();

		new_patch_data.store(false, std::memory_order_release);

		auto load_status = patch_playloader.handle_file_events();
		if (!load_status.success) {
			notify_queue.put({load_status.error_string, Notification::Priority::Error, 1500});

		} else if (load_status.error_string.size()) {
			notify_queue.put({load_status.error_string, Notification::Priority::Status, 1500});
		}

		patch_playloader.update_rebalance_trials(lv_tick_get());
	}
};

} // namespace MetaModule
