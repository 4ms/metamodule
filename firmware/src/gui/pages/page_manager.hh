#pragma once
#include "fs/helpers.hh"
#include "gui/elements/screensaver.hh"
#include "gui/knobset_button.hh"
#include "gui/notify/clip_indicators.hh"
#include "gui/notify/display.hh"
#include "gui/notify/queue.hh"
#include "gui/slsexport/comp_init.hh"
#include "metaparams.hh"
#include "params_state.hh"
#include "patch_file/file_storage_proxy.hh"
#include "patch_file/patch_switcher.hh"
#include "patch_play/patch_mod_queue.hh"
#include "patch_play/patch_playloader.hh"
#include "user_settings/settings_file.hh"

#include "gui/pages/fullscreen_graphic.hh"
#include "gui/pages/jackmaps.hh"
#include "gui/pages/knobmap.hh"
#include "gui/pages/knobset_view.hh"
#include "gui/pages/main_menu.hh"
#include "gui/pages/midi_map_view.hh"
#include "gui/pages/module_list.hh"
#include "gui/pages/module_view/module_view.hh"
#include "gui/pages/page_list.hh"
#include "gui/pages/patch_selector.hh"
#include "gui/pages/patch_view.hh"
#include "gui/pages/system_menu.hh"

#include "vcv_plugin/internal/osdialog-mm.hh"

namespace MetaModule
{

class PageManager {
	SlsComponentInit sls_comp_init;

	PatchFileChangeChecker file_change_checker;
	MissingPluginScanner missing_plugins;

	PatchSelectorSubdirPanel subdir_panel;
	FileBrowserDialog file_browser;
	FileSaveDialog file_save_dialog;

	PatchContext info;
	PageList page_list;
	GuiState gui_state;
	ButtonLight button_light;
	ClipIndicators clip_indicators;
	Screensaver &screensaver;
	ReloadPatch patch_reloader;
	PatchSwitcher patch_switch;

	MainMenuPage page_mainmenu{info};
	PatchSelectorPage page_patchsel{info, subdir_panel};
	PatchViewPage page_patchview{info, file_save_dialog};
	ModuleViewPage page_module{info};
	KnobSetViewPage page_knobsetview{info};
	KnobMapPage page_knobmap{info};
	SystemMenuPage page_systemmenu{info};
	ModuleListPage page_modulelist{info};
	JackMapViewPage page_jackmap{info};
	MidiMapViewPage page_midimap{info};
	FullscreenGraphicPage page_fullscreen_graphic{info};

	enum class MidiPCLoadState { Idle, Requesting, Loading };
	PatchLocation midi_pc_target_loc{};
	PageId midi_pc_target_page = PageId::PatchView;

	// A NAV button's page, waiting for the current page to let go (e.g. a patch file is saving)
	std::optional<PageId> pending_nav_page;

public:
	PageBase *cur_page = &page_mainmenu;

	PageManager(FileStorageProxy &patch_storage,
				OpenPatchManager &open_patch_manager,
				PatchPlayLoader &patch_playloader,
				ParamsMidiState &params,
				MetaParams &metaparams,
				NotificationQueue &notify_queue,
				PatchModQueue &patch_mod_queue,
				PluginManager &plugin_manager,
				UserSettings &settings,
				Screensaver &screensaver,
				FatFileIO &ramdisk)
		: file_change_checker{patch_storage, open_patch_manager, notify_queue, settings.filesystem}
		, missing_plugins{plugin_manager, lv_layer_sys(), settings.missing_plugins}
		, file_browser{patch_storage, notify_queue}
		, file_save_dialog{patch_storage, subdir_panel}
		, info{.patch_storage = patch_storage,
			   .open_patch_manager = open_patch_manager,
			   .patch_playloader = patch_playloader,
			   .params = params,
			   .metaparams = metaparams,
			   .notify_queue = notify_queue,
			   .patch_mod_queue = patch_mod_queue,
			   .page_list = page_list,
			   .gui_state = gui_state,
			   .settings = settings,
			   .plugin_manager = plugin_manager,
			   .ramdisk = ramdisk,
			   .file_change_checker = file_change_checker,
			   .file_browser = file_browser,
			   .missing_plugins = missing_plugins}
		, screensaver{screensaver}
		, patch_reloader{patch_storage, open_patch_manager, settings.filesystem}
		, patch_switch{patch_reloader, info.patch_playloader, missing_plugins} {

		// Register file browser with VCV to support osdialog/async_dialog_filebrowser
		register_file_browser_vcv(file_browser, file_save_dialog);
	}

	void init() {
		page_list.request_initial_page(PageId::MainMenu, {});
		button_light.display_knobset(0);
	}

	// Request a specific page (used by the simulator to jump directly to a page
	// for screenshots/testing, bypassing manual navigation).
	void request_page(PageId id, PageArguments args = {}) {
		page_list.request_initial_page(id, args);
	}

	void update_current_page() {

		handle_knobset_change();

		handle_midi_pc_patch_load();

		update_screensaver();

		handle_back_event();

		handle_function_buttons();

		update_button_lights();

		if (auto newpage = page_list.get_requested_page()) {
			if (newpage->page) {
				cur_page->blur();
				cur_page = newpage->page;
				// debug_print_args(newpage);
				cur_page->focus(newpage->args);
			}
		} else {
			handle_dialog_popups();
		}

		handle_audio_errors();

		handle_notifications();

		handle_write_settings();

		screensaver.update();

		// Pages that use the Control encoder (e.g. ModuleView) took its motion: don't let it build up for later
		info.metaparams.ctl_encoder.use_motion();
		info.metaparams.ctl_encoder_button.clear_events();
	}

	// Blur the current page and jump to MainMenu if we're on a page related to a patch.
	// Pages like ModuleView hold objects created by plugin code (e.g. a VCV context menu),
	// so this must be called before a plugin is unloaded.
	void leave_patch_pages() {
		auto cur_page_id = page_list.current_page();
		if (cur_page_id != PageId::MainMenu && cur_page_id != PageId::PatchSel && cur_page_id != PageId::SystemMenu) {
			cur_page->blur();
			page_list.request_new_page_no_history(PageId::MainMenu, {});
			cur_page = page_list.page(PageId::MainMenu);
			cur_page->focus({});
		}
	}

	// Opens a patch from file data that didn't come from a patch volume (e.g.
	// Dev Drive), jumps to PatchView and plays it. The patch is in RamDisk,
	// like a new untitled patch.
	Result play_patch_file(std::span<char> file_data, std::string_view filename) {
		auto &patches = info.open_patch_manager;
		PatchLocation loc{filename, Volume::RamDisk};

		// Pages might be displaying the patch that's about to be replaced
		leave_patch_pages();

		// Replace a previous version of this patch
		if (auto existing = patches.find_open_patch(loc))
			patches.close_open_patch(existing);

		auto max_open_patches = std::max<uint32_t>(info.settings.filesystem.max_open_patches, 2u) - 1;
		if (!patches.have_space_to_open_patch(max_open_patches))
			return {false, "Too many unsaved patches open! Save or close some."};

		if (!patches.open_patch(file_data, loc, 0))
			return {false, "Error parsing patch"};

		patches.start_viewing(loc);

		gui_state.force_redraw_patch = true;
		page_list.request_new_page_no_history(PageId::PatchView, {.patch_loc_hash = PatchLocHash{loc}});
		info.patch_playloader.request_load_view_patch();

		return {.success = true};
	}

	void handle_dialog_popups() {
		if (file_browser.is_visible()) {
			if (gui_state.back_button.is_just_released())
				file_browser.back_event();
			file_browser.update();

			gui_state.file_browser_visible.register_state(true);

		} else if (file_save_dialog.is_visible()) {
			if (gui_state.back_button.is_just_released())
				file_save_dialog.back_event();

			file_save_dialog.update();

			gui_state.file_browser_visible.register_state(true);

		} else if (missing_plugins.is_active()) {
			missing_plugins.process();

		} else {
			gui_state.file_browser_visible.register_state(false);

			// If we're on any page related to a patch and the view patch ptr gets set to null:
			// that means an external event unloaded it (e.g. failed patch load via MIDI PC)
			// So, immediately jump to MainMenu
			if (!info.open_patch_manager.get_view_patch())
				leave_patch_pages();

			// The missing plugins popup can be shown over any page: Back answers it,
			// and the page doesn't see the Back press
			if (missing_plugins.is_visible() && gui_state.back_button.is_just_released())
				missing_plugins.cancel();

			cur_page->update();

			// Don't let old events do surprising things when you change pages
			gui_state.file_browser_visible.clear_events();
		}
	}

	void handle_knobset_change() {

		// Sync to knobset changes due to loading/reloading a patch
		if (info.patch_playloader.did_reset_knob_set())
			info.page_list.set_active_knobset(0);

		// Patch must be valid, playing, and have at least one knobset
		if (auto patch = info.open_patch_manager.get_playing_patch(); patch != nullptr) {
			if (int num_knobsets = patch->knob_sets.size(); num_knobsets > 0) {
				auto &metaparams = info.metaparams;

				std::optional<int> next_knobset = std::nullopt;
				int cur_knobset = info.page_list.get_active_knobset();

				// Detect MIDI CC
				if (info.settings.midi.knobset_control == MidiSettings::KnobsetControl::Enabled) {
					auto last_cc = info.params.last_midi_cc;
					int8_t ks_cc = info.settings.midi.knobset_cc & 127;
					auto midi_chan = info.settings.midi.knobset_channel - 1;

					if (last_cc.num == ks_cc && last_cc.channel == midi_chan) {
						if (last_cc.value != cur_knobset && last_cc.value < num_knobsets) {
							next_knobset = last_cc.value;
							last_cc.num = -1;
						}
					}
				}

				// Detect Back Button + Encoder
				if (auto knobset_change = metaparams.rotary_with_metabutton.use_motion(); knobset_change != 0) {
					next_knobset = MathTools::wrap<int>(knobset_change + cur_knobset, 0, num_knobsets - 1);
				}

				// Detect KnobSet button + Button expander button N: Knob Set N
				if (auto events = take_knobset_button_events(); events && std::countr_zero(events) % 8 < num_knobsets) {
					next_knobset = std::countr_zero(events) % 8;
				}

				// Detect Back button + Button expander
				// Filter out disconnected button expanders and ones for which this feature is not enabled
				else if (auto exp =
							 (info.settings.button_exp_knobset.button_expander & metaparams.button_exp_connected))
				{
					bool back_pressed = true;

					if (info.settings.button_exp_knobset.require_back) {
						back_pressed = metaparams.meta_buttons[0].is_pressed();

						if (metaparams.meta_buttons[0].is_just_pressed()) {
							// Clear all events when pressing Back
							metaparams.ext_buttons_high_events = 0;
						}
					}

					// turn bit mask 0bwxyz into 0xWWXXYYZZ
					auto mask = ((exp & 0b0001) ? 0x000000FFu : 0) | ((exp & 0b0010) ? 0x0000FF00u : 0) |
								((exp & 0b0100) ? 0x00FF0000u : 0) | ((exp & 0b1000) ? 0xFF000000u : 0);

					if (back_pressed && (metaparams.ext_buttons_high_events & mask)) {
						// Get and clear events on the enabled expander(s)
						auto events = metaparams.ext_buttons_high_events & mask;
						metaparams.ext_buttons_high_events &= ~mask;

						auto firstbit = std::countr_zero(events) % 8;
						if (firstbit < num_knobsets) {
							next_knobset = firstbit;
							if (info.settings.button_exp_knobset.require_back) {
								metaparams.ignore_metabutton_release = true;
							}
						}
					}
				}

				// Perform the knob set change:
				if (next_knobset.has_value()) {
					info.patch_mod_queue.put(ChangeKnobSet{.knobset_num = (unsigned)*next_knobset});
					info.page_list.set_active_knobset(*next_knobset);
					std::string ks_name = patch->valid_knob_set_name(*next_knobset);

					bool patchview_knobset_visible = cur_page == page_list.page(PageId::PatchView) &&
													 info.settings.patch_view.show_knobset_name &&
													 lv_obj_get_scroll_y(ui_PatchViewPage) < 20;
					bool knobsetview = cur_page == page_list.page(PageId::KnobSetView);

					if (!patchview_knobset_visible && !knobsetview) {
						info.notify_queue.put(
							{"Using Knob Set \"" + ks_name + "\"", Notification::Priority::Status, 600});
					}

					button_light.display_knobset(*next_knobset);
				}
			}
		}

		if (button_light.display_knobset() != info.page_list.get_active_knobset()) {
			button_light.display_knobset(info.page_list.get_active_knobset());
		}

		// While KnobSet is held, the Button Expander buttons only choose knob sets
		take_knobset_button_events();
	}

	// While the KnobSet function button is held: takes the Button Expander buttons' presses (they don't go to the
	// page, and the audio ignores them too)
	uint32_t take_knobset_button_events() {
		auto &metaparams = info.metaparams;
		auto &knobset_button = metaparams.function_button(FunctionButton::KnobSet);

		// Forget the presses from before it was held
		if (knobset_button.is_just_pressed())
			metaparams.ext_buttons_high_events = 0;
		knobset_button.is_just_released();

		if (!knobset_button.is_pressed())
			return 0;

		auto events = metaparams.ext_buttons_high_events;
		metaparams.ext_buttons_high_events = 0;
		metaparams.ext_buttons_low_events = 0;
		return events;
	}

	void update_button_lights() {
		using enum ButtonLight::PlayState;
		auto play = info.patch_playloader.is_playing()			? Playing :
					info.open_patch_manager.get_playing_patch() ? Paused :
																  NoPatch;
		button_light.update(play, info.metaparams.function_button(FunctionButton::KnobSet).is_pressed(), lv_tick_get());
	}

	// The function buttons (prox's panel): NAV1-6 jump to pages, PLAY plays or pauses. (KNOBSET is in
	// handle_knobset_change())
	void handle_function_buttons() {
		for (auto nav : {FunctionButton::Nav1,
						 FunctionButton::Nav2,
						 FunctionButton::Nav3,
						 FunctionButton::Nav4,
						 FunctionButton::Nav5,
						 FunctionButton::Nav6})
		{
			auto &button = info.metaparams.function_button(nav);
			button.is_just_released();
			if (button.is_just_pressed()) {
				// As Back: a press only wakes the screensaver
				if (screensaver.is_active())
					screensaver.wake();
				else if (auto page = nav_button_page(nav))
					pending_nav_page = page;
			}
		}

		auto &play = info.metaparams.function_button(FunctionButton::Play);
		play.is_just_released();
		if (play.is_just_pressed()) {
			screensaver.wake();
			// (Resuming can ask about missing plugins: not while that's already happening)
			if (!missing_plugins.is_active() && !missing_plugins.is_visible())
				cur_page->toggle_play();
		}

		if (pending_nav_page)
			handle_nav();
	}

	static std::optional<PageId> nav_button_page(FunctionButton nav) {
		switch (nav) {
			case FunctionButton::Nav1:
				return PageId::MainMenu;
			case FunctionButton::Nav2:
				return PageId::PatchView;
			case FunctionButton::Nav3:
				return PageId::KnobSetView;
			case FunctionButton::Nav5:
				return PageId::JackMapView;
			default: // Nav4: Mixer (to do), Nav6: user's choice (to do)
				return std::nullopt;
		}
	}

	// Leaves the current page for pending_nav_page, as if Back closed what's open, and then the page was chosen
	void handle_nav() {
		// Saving a patch: go when it's done
		if (info.patch_playloader.is_saving())
			return;

		auto target = *pending_nav_page;
		pending_nav_page.reset();

		PageArguments args{};
		if (target != PageId::MainMenu) {
			// The pages of the open patch
			if (!info.open_patch_manager.get_view_patch())
				return;

			args.patch_loc = info.open_patch_manager.get_view_patch_loc();
			args.patch_loc_hash = info.open_patch_manager.get_view_patch_loc_hash();

			if (target == PageId::KnobSetView) {
				bool viewing_playing_patch = info.open_patch_manager.get_view_patch_loc_hash() ==
											 info.open_patch_manager.get_playing_patch_loc_hash();
				args.view_knobset_id = viewing_playing_patch ? page_list.get_active_knobset() : 0;
			}
		}

		// Loading missing plugins: Back doesn't stop that either
		if (missing_plugins.is_active())
			return;

		// Close the dialogs over the page
		if (file_browser.is_visible())
			file_browser.hide();
		if (file_save_dialog.is_visible())
			file_save_dialog.hide();
		if (missing_plugins.is_visible())
			missing_plugins.cancel();

		if (!cur_page->prepare_to_leave())
			return;

		page_list.update_state(cur_page->id, cur_page->args);
		page_list.request_new_page(target, args);
	}

	void handle_midi_pc_patch_load() {
		if (!info.settings.midi_pc_patch_load.enabled)
			return;

		if (auto &pc = info.params.last_midi_pc; pc.num >= 0) {
			for (auto const &entry : info.settings.midi_pc_patch_load.entries) {
				bool chan_match = (entry.channel == 0) || (entry.channel == (uint32_t)pc.channel + 1);
				if (chan_match && entry.pc == (uint32_t)pc.num) {
					auto [filename, vol] = split_volume(entry.path);
					midi_pc_target_loc = PatchLocation{std::string(filename), vol};

					// Stay on a similar page after the new patch loads, if we're on a
					// per-patch mapping page. Otherwise fall back to the Patch View page.
					midi_pc_target_page = [this] {
						switch (cur_page->id) {
							case PageId::KnobSetView:
							case PageId::KnobMap:
								return PageId::KnobSetView;
							case PageId::JackMapView:
								return PageId::JackMapView;
							default:
								return PageId::PatchView;
						}
					}();

					// Clear cc events so we don't change knobsets with stale events
					info.params.last_midi_cc.num = -1;

					auto result = patch_switch.jump_to_patch(midi_pc_target_loc, [this]() {
						PageArguments args;
						args.patch_loc_hash = PatchLocHash{midi_pc_target_loc};

						if (midi_pc_target_page == PageId::KnobSetView)
							args.view_knobset_id = page_list.get_active_knobset();

						if (midi_pc_target_page != PageId::PatchView) {
							std::string msg = "MIDI PC: " + info.open_patch_manager.get_view_patch_filename();
							info.notify_queue.put({msg, Notification::Priority::Status, 1000});
						}

						gui_state.force_redraw_patch = true;
						page_list.request_new_page_no_history(midi_pc_target_page, args);
						info.patch_playloader.request_load_view_patch();
					});
					if (!result.success) {
						info.notify_queue.put({"MIDI PC: error loading patch: " + result.error_string,
											   Notification::Priority::Error,
											   2000});
					}
				}
			}
			pc.num = -1;
		}
	}

	void update_screensaver() {
		// Wake screen saver on knob movement
		if (screensaver.is_active() && screensaver.can_wake_on_knob()) {
			for (auto const &knob : info.params.knobs) {
				if (knob.changed) {
					screensaver.wake();
					break;
				}
			}
		}
	}

	void handle_back_event() {
		// Interpret and pass on back button events
		if (info.metaparams.meta_buttons[0].is_just_released()) {
			if (!screensaver.is_active()) {
				if (!info.metaparams.ignore_metabutton_release)
					gui_state.back_button.register_falling_edge();
				else
					info.metaparams.ignore_metabutton_release = false;
			}
			screensaver.wake();
		}
	}

	void handle_notifications() {
		if (lv_obj_get_y(ui_MessagePanel) < -30) {
			if (auto msg = info.notify_queue.get()) {
				screensaver.wake();
				using enum NotificationSettings::Amount;
				using enum Notification::Priority;
				// All -> Error + Info + Status
				// Fewer -> Error + Info
				// Critical -> Error
				if ((info.settings.notifications.amount == All || msg->priority == Error) ||
					(info.settings.notifications.amount == Fewer && msg->priority == Info))
				{
					DisplayNotification::show(*msg, info.settings.notifications.animation);
				}

				pr_info("Notify: %s (%u)\n", msg->message.c_str(), msg->duration_ms);
			}
		}

		// Handle audio overload flashing red
		DisplayNotification::flash_overload(info.metaparams.audio_overruns);

		// Output clip indicators
		uint32_t enabled_jacks = !info.settings.notifications.clip_indicators  ? 0u :
								 info.settings.notifications.clip_patched_only ? info.metaparams.jack_senses :
																				 ~0u;

		clip_indicators.update(info.metaparams.clipped_outs, enabled_jacks, lv_tick_get());

		info.metaparams.clipped_outs = 0;

		// Handle catchup notification from patch player
		if (auto panel_knob_id = info.patch_playloader.is_panel_knob_catchup_inaccessible()) {
			std::string msg =
				"Knob " + std::string(PanelDef::get_map_param_name(*panel_knob_id)) +
				" cannot reach the mapped parameter's value. Adjust the Min/Max or your Knob Catchup preferences.";
			info.notify_queue.put({msg, Notification::Priority::Info, 3000});
		}
	}

	void handle_audio_errors() {
		if (info.patch_playloader.did_audio_overrun()) {
			// Overloads during re-balancing trials are expected, so don't send notifications
			if (!info.patch_playloader.rebalance_trials_active())
				info.notify_queue.put({"Audio stopped: patch load > 99%.", Notification::Priority::Error, 1000});

			info.patch_playloader.clear_audio_overrun();
		}
	}

	void handle_write_settings() {
		if (gui_state.do_write_settings) {
			if (!Settings::write_settings(info.patch_storage, info.settings, Volume::NorFlash)) {
				pr_err("Failed to write settings file\n");
			} else
				pr_info("Wrote settings\n");

			gui_state.do_write_settings = false;
		}
	}

	void debug_print_args(auto newpage) {
		PatchLocation nullloc{"", Volume::MaxVolumes};
		pr_trace("Args: mod: %d, panel: %d, set: %d, patchnamehash: %u\n",
				 newpage->args->module_id.value_or(88),
				 newpage->args->mappedknob_id.value_or(88),
				 newpage->args->view_knobset_id.value_or(88),
				 (unsigned)newpage->args->patch_loc_hash.value_or(nullloc).filehash);

		if (newpage->args->element_indices) {
			auto i = newpage->args->element_indices.value();
			pr_trace("Ind: %d %d %d %d\n", i.param_idx, i.input_idx, i.output_idx, i.light_idx);
		}

		if (newpage->args->element_counts) {
			auto i = newpage->args->element_counts.value();
			pr_trace("Cnt: %zu %zu %zu %zu\n", i.num_params, i.num_inputs, i.num_outputs, i.num_lights);
		}
	}
};

} // namespace MetaModule
