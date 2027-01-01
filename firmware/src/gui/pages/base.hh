#pragma once
#include "delay.hh"
#include "dynload/plugin_manager.hh"
#include "gui/gui_state.hh"
#include "gui/notify/queue.hh"
#include "gui/pages//file_browser/file_browser.hh"
#include "gui/pages/missing_plugin_scan.hh"
#include "gui/pages/page_args.hh"
#include "gui/pages/page_list.hh"
#include "params/metaparams.hh"
#include "params/params_state.hh"
#include "patch_file/change_checker.hh"
#include "patch_file/file_storage_proxy.hh"
#include "patch_file/open_patch_manager.hh"
#include "patch_play/knobset_removal.hh"
#include "patch_play/patch_mod_queue.hh"
#include "patch_play/patch_playloader.hh"
#include "user_settings/settings.hh"
#include "util/poll_change.hh"

// Use for helpers:

namespace MetaModule
{

struct PatchContext {
	FileStorageProxy &patch_storage;
	OpenPatchManager &open_patch_manager;
	PatchPlayLoader &patch_playloader;
	ParamsMidiState &params;
	MetaParams &metaparams;
	NotificationQueue &notify_queue;
	PatchModQueue &patch_mod_queue;
	PageList &page_list;
	GuiState &gui_state;
	UserSettings &settings;
	PluginManager &plugin_manager;
	FatFileIO &ramdisk;
	PatchFileChangeChecker &file_change_checker;
	FileBrowserDialog &file_browser;
	MissingPluginScanner &missing_plugins;
};

struct PageBase {
	FileStorageProxy &patch_storage;
	OpenPatchManager &patches;
	PatchPlayLoader &patch_playloader;
	ParamsMidiState &params;
	MetaParams &metaparams;
	NotificationQueue &notify_queue;
	PatchModQueue &patch_mod_queue;
	PageList &page_list;
	GuiState &gui_state;
	UserSettings &settings;
	FileBrowserDialog &file_browser;

	PageArguments args;

	PatchFileChangeChecker &file_change_checker;
	PollChange file_change_poll{500};

	MissingPluginScanner &missing_plugins;

	PageId id;

	//Note: LVGL cannot deal with canvas larger than 2047 because there are only 11 bits for the height. 2047 / 180 = 11.4
	static constexpr uint32_t MaxBufferHeight = 11 * 180;
	static constexpr uint32_t MaxBufferPixels = MaxBufferHeight * 320;

	static constexpr uint32_t DefaultBufferWidth = MaxBufferPixels / MaxBufferHeight;

	static inline std::array<lv_color_t, MaxBufferHeight * DefaultBufferWidth> page_pixel_buffer;

	lv_group_t *group = nullptr;
	lv_obj_t *screen = nullptr;

	bool displays_suspended = false;

	PageBase(PatchContext info, PageId id)
		: patch_storage{info.patch_storage}
		, patches{info.open_patch_manager}
		, patch_playloader{info.patch_playloader}
		, params{info.params}
		, metaparams{info.metaparams}
		, notify_queue{info.notify_queue}
		, patch_mod_queue{info.patch_mod_queue}
		, page_list{info.page_list}
		, gui_state{info.gui_state}
		, settings{info.settings}
		, file_browser{info.file_browser}
		, file_change_checker{info.file_change_checker}
		, missing_plugins{info.missing_plugins}
		, id{id} {
		page_list.register_page(this, id);
	}

	virtual ~PageBase() = default;

	void init_bg(lv_obj_t *screen_ptr) {
		group = lv_group_create();
		screen = screen_ptr;
		lv_obj_set_size(screen, 320, 240); //TODO: use Screen Conf, not hard-set values
		lv_obj_set_style_bg_color(screen, lv_color_black(), LV_STATE_DEFAULT);
	}

	void focus(PageArguments const *args) {
		gui_state.back_button.clear_events();
		metaparams.rotary_button.clear_events();

		if (group) {
			lv_indev_set_group(lv_indev_get_next(nullptr), group);
		}

		// copy args to the PageBase instance
		if (args)
			this->args = *args;
		prepare_focus();

		if (screen)
			lv_scr_load(screen);
	}

	void load_prev_page() {
		page_list.request_last_page();
	}

	void load_page(PageId next_page, PageArguments new_args) {
		page_list.update_state(id, args);
		page_list.request_new_page(next_page, new_args);
	}

	virtual void prepare_focus() {
	}

	virtual void blur() {
	}

	virtual void update() {
	}

	// Stop drawing module displays, in a way that they can be prepared again later
	virtual void release_displays() {
	}

	// A module can only draw each of its displays in one place at a time. While the Idle Display
	// is shown on top of this page, the page must not draw any module displays.
	void suspend_displays() {
		displays_suspended = true;
		release_displays();
	}

	// The page prepares its displays again the next time it draws them
	void resume_displays() {
		displays_suspended = false;
	}

	bool patch_is_playing(std::optional<PatchLocHash> patch_loc_hash) {
		if (patch_loc_hash.has_value()) {
			return (patch_loc_hash.value() == patches.get_playing_patch_loc_hash());
		} else {
			return false;
		}
	}

	// Removes a knob set from the view patch if it has no mappings.
	// The caller is responsible for telling the patch player to do the same.
	bool remove_empty_view_knobset(uint32_t set_id) {
		auto patch = patches.get_view_patch();
		if (!patch)
			return false;

		std::string name = patch->valid_knob_set_name(set_id);

		if (!remove_empty_knobset(*patch, set_id))
			return false;

		page_list.remove_knobset_from_history(patches.get_view_patch_loc_hash(), set_id, patch->knob_sets.size());

		if (patches.get_playing_patch() == patch) {
			auto active = knobset_idx_after_removal(page_list.get_active_knobset(), set_id, patch->knob_sets.size());
			page_list.set_active_knobset(active);
		}

		notify_queue.put({"Removed empty Knob Set \"" + name + "\"", Notification::Priority::Info, 1500});
		return true;
	}

	// Some pages call this periodically
	void poll_patch_file_changed() {
		if (patch_playloader.is_saving())
			return;

		file_change_poll.poll(get_time(), [this] {
			auto playing_patch = patches.get_playing_patch();

			if (playing_patch) {
				const auto status = file_change_checker.check_patch(patches.get_playing_patch_loc());

				if (status == PatchFileChangeChecker::Status::DidReload) {
					notify_queue.put({"New patch file detected, refreshed", Notification::Priority::Status, 800});

					// patch file was reloaded from disk: start missing plugin scan procedure
					missing_plugins.start(playing_patch, group, [this](bool) {
						patch_playloader.request_reload_playing_patch(false);

						if (patches.get_playing_patch() == patches.get_view_patch()) {
							gui_state.force_redraw_patch = true;
							gui_state.view_patch_file_changed = true;
						}
					});
				}

				if (status == PatchFileChangeChecker::Status::FailLoadFile) {
					pr_err("Error: Failed to load playing patch file: '%s')\n",
						   patches.get_playing_patch_loc().filename.c_str());
				}
			}

			auto view_patch = patches.get_view_patch();
			if (view_patch && view_patch != playing_patch) {
				const auto status = file_change_checker.check_patch(patches.get_view_patch_loc());

				if (status == PatchFileChangeChecker::Status::DidReload) {
					notify_queue.put({"New patch file detected, refreshed", Notification::Priority::Status, 800});

					missing_plugins.start(view_patch, group, [this](bool) {
						gui_state.force_redraw_patch = true;
						gui_state.view_patch_file_changed = true;
					});
				}

				if (status == PatchFileChangeChecker::Status::FailLoadFile) {
					pr_err("Error: File failed to auto reload\n");
				}
			}

			return false; //ignored
		});
	}
};
} // namespace MetaModule
