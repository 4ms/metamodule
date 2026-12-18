#pragma once
#include "debug.hh"
#include "delay.hh"
#include "drivers/fusb302.hh"
#include "dynload/plugin_manager.hh"
#include "dynload/preload_plugins.hh"
#include "gui/button_exp_nav.hh"
#include "gui/notify/jack_sense_monitor.hh"
#include "gui/notify/notification.hh"
#include "gui/pages/page_manager.hh"
#include "params/params_dbg_print.hh"
#include "params/params_state.hh"
#include "params/sync_params.hh"
#include "patch_file/file_storage_proxy.hh"
#include "patch_play/patch_playloader.hh"
#include "screen/lvgl_driver.hh"
#include "thorvg.h"
#include "usb/usb_connection_monitor.hh"

namespace MetaModule
{

class Ui {
private:
	SyncParams &sync_params;
	PatchPlayLoader &patch_playloader;

	NotificationQueue notify_queue;
	PageManager page_manager;
	UsbConnectionMonitor usb_monitor;
	JackSenseMonitor jack_sense_monitor;
	ParamsMidiState params;
	MetaParams metaparams;
	UserSettings settings;
	Screensaver screensaver{settings.screensaver};

	ParamDbgPrint print_dbg_params{params, metaparams};

public:
	Ui(PatchPlayLoader &patch_playloader,
	   FileStorageProxy &patch_storage,
	   OpenPatchManager &open_patch_manager,
	   SyncParams &sync_params,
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

		MMDisplay::init(metaparams, screensaver);
		Gui::init_lvgl_styles();

		if (!Settings::read_settings(patch_storage, &settings, Volume::NorFlash)) {
			pr_err("Could not read settings file: running with defaults, leaving the file alone\n");
			settings = UserSettings{};
			// Note: don't write defaults back to disk: a temporary glitch in reading (M4 stuck on
			// a bad SD card or USB drive) should not mean the user's setting are wiped out.
		}

		patch_playloader.connect_user_settings(&settings);
		patch_playloader.connect_notification_queue(&notify_queue);

		patch_playloader.request_new_audio_settings(
			settings.audio.sample_rate, settings.audio.block_size, settings.audio.max_overrun_retries);

		patch_playloader.update_param_catchup_mode();

		ModuleFactory::setModuleDisplayName("HubMedium", "Panel");

		tvg::Initializer::init(0, tvg::CanvasEngine::Sw);
	}

	void update_screen() {
		auto now = HAL_GetTick();
		if ((now - last_lv_update_tm) > 2) {
			last_lv_update_tm = now;
			lv_timer_handler();
		}
	}

	// Live loads for the Wi-Fi interface (not set: no Wi-Fi)
	void set_wifi_live_block(WifiLiveBlock *block) {
		page_manager.set_wifi_live_block(block);
	}

	void update_page() {
		auto now = HAL_GetTick();
		if ((now - last_page_update_tm) > 16) {
			last_page_update_tm = now;
			page_update_task();
		}

		// Uncomment to enable:
		// print_dbg_params.output_debug_info(HAL_GetTick());
		// print_dbg_params.output_load(HAL_GetTick());
	}

	TextDisplayWatcher &displays() {
		return params.text_displays;
	}

	ParamValueStringWatcher &param_value_string() {
		return params.param_value_string;
	}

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

	void load_initial_patch() {
		page_manager.init();

		if (settings.load_initial_patch) {
			pr_dbg("Loading initial patch '%s' on vol %u\n",
				   settings.initial_patch_name.c_str(),
				   settings.initial_patch_vol);
			patch_playloader.load_initial_patch(settings.initial_patch_name, settings.initial_patch_vol);
		} else {
			pr_dbg("Not loading initial patch (disabled in settings)\n");
		}
	}

	// Release any GUI objects created by plugin code, before a plugin is unloaded
	void release_plugin_objects() {
		page_manager.leave_patch_pages();
	}

	Result play_patch_file(std::span<char> file_data, std::string_view filename) {
		return page_manager.play_patch_file(file_data, filename);
	}

	Result load_patch_file(std::string_view path) {
		return page_manager.load_patch_file(path);
	}

	void notify_error(std::string const &message) {
		notify_queue.put({message, Notification::Priority::Error, 2000});
	}

	bool midi_feedback_enabled() const {
		return settings.midi.midi_feedback == MidiSettings::MidiFeedback::Enabled;
	}

	UserSettings &get_settings() {
		return settings;
	}

	NotificationQueue &get_notify_queue() {
		return notify_queue;
	}

	std::atomic<bool> new_patch_data = false;

private:
	void page_update_task() {
		// Clear all accumulated knob change events
		for (auto &knob : params.knobs) {
			knob.changed = false;
		}

		[[maybe_unused]] bool read_ok = sync_params.read_sync(params, metaparams);

		usb_monitor.update(metaparams.usb_connection, notify_queue);
		jack_sense_monitor.update(metaparams.jack_sense_faults, notify_queue);

		// Experimental?
		// button_expander_nav(metaparams);

		page_manager.update_current_page();

		new_patch_data.store(false, std::memory_order_release);

		auto load_status = patch_playloader.handle_file_events();
		if (!load_status.success) {
			notify_queue.put({load_status.error_string, Notification::Priority::Error, 1500});

		} else if (load_status.error_string.size()) {
			notify_queue.put({load_status.error_string, Notification::Priority::Status, 1500});
		}

		// Advance the load re-balancing trials (started by the Load Balance
		// panel or automatically, per the Auto Re-balance preference)
		patch_playloader.update_rebalance_trials(lv_tick_get());
	}

	uint32_t last_page_update_tm = 0;
	uint32_t last_lv_update_tm = 0;
};

} // namespace MetaModule
