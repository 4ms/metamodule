#pragma once
#include "CoreModules/moduleFactory.hh"
#include "fat_file_io.hh"
#include "gui/gui_state.hh"
#include "gui/helpers/lv_helpers.hh"
#include "gui/helpers/module_name.hh"
#include "gui/helpers/selected_display.hh"
#include "gui/notify/queue.hh"
#include "gui/pages/keyboard_entry.hh"
#include "gui/pages/module_view/automap.hh"
#include "gui/pages/module_view/expander_popup.hh"
#include "gui/pages/page_list.hh"
#include "gui/pages/roller_popup.hh"
#include "gui/slsexport/meta5/ui.h"
#include "gui/slsexport/ui_local.h"
#include "patch_play/patch_mod_queue.hh"
#include "patch_play/patch_playloader.hh"
#include "patch_play/randomize_param.hh"
#include "patch_play/reset_param.hh"
#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace MetaModule
{

class ModuleViewActionMenu {
	struct Preset {
		std::string fname{};
		std::string path{};
	};

public:
	ModuleViewActionMenu(PatchModQueue &patch_mod_queue,
						 OpenPatchManager &patches,
						 PageList &page_list,
						 PatchPlayLoader &patch_playloader,
						 NotificationQueue &notify_queue,
						 FatFileIO &ramdisk,
						 GuiState &gui_state)
		: ramdisk{ramdisk}
		, patches{patches}
		, page_list{page_list}
		, patch_playloader{patch_playloader}
		, patch_mod_queue{patch_mod_queue}
		, gui_state{gui_state}
		, notify_queue{notify_queue}
		, auto_map{patch_mod_queue, patches, notify_queue}
		, randomizer{patch_mod_queue}
		, reset_params_{patch_mod_queue}
		, group(lv_group_create())
		, moduleViewActionPresetBut{create_lv_list_button(ui_ModuleViewActionMenu, "Presets")}
		, moduleViewActionBypassBut{create_lv_list_button(ui_ModuleViewActionMenu, "Bypass: Off")}
		, moduleViewActionRenameBut{create_lv_list_button(ui_ModuleViewActionMenu, "Rename...")}
		, moduleViewActionResetNameBut{create_lv_list_button(ui_ModuleViewActionMenu, "Reset name")}
		, moduleViewActionReplaceBut{create_lv_list_button(ui_ModuleViewActionMenu, "Replace...")}
		, moduleViewActionMoveBut{create_lv_list_button(ui_ModuleViewActionMenu, "Move")}
		, moduleViewActionExpanderBut{create_lv_list_button(ui_ModuleViewActionMenu, "Expanders...")}
		, moduleViewActionSelectDisplayBut{create_lv_list_button(ui_ModuleViewActionMenu, "Idle Display: Off")} {
		lv_obj_set_parent(ui_ModuleViewActionMenu, lv_layer_top());
		lv_show(ui_ModuleViewActionMenu);
		lv_show(moduleViewActionPresetBut);
		lv_show(moduleViewActionBypassBut);
		lv_show(moduleViewActionRenameBut);
		lv_hide(moduleViewActionResetNameBut);

		rename_textarea = lv_textarea_create(lv_layer_top());
		lv_hide(rename_textarea);
		lv_textarea_set_max_length(rename_textarea, AliasNameString::capacity);
		lv_textarea_set_one_line(rename_textarea, true);
		lv_obj_set_width(rename_textarea, 300); // screen width (320) minus 10px margin each side
		lv_obj_set_style_bg_opa(rename_textarea, LV_OPA_COVER, 0);
		lv_obj_set_style_border_color(rename_textarea, lv_color_white(), LV_PART_CURSOR | LV_STATE_DEFAULT);
		lv_obj_set_style_border_opa(rename_textarea, LV_OPA_COVER, LV_PART_CURSOR | LV_STATE_DEFAULT);
		lv_obj_set_style_border_width(rename_textarea, 1, LV_PART_CURSOR | LV_STATE_DEFAULT);
		lv_obj_set_style_border_side(rename_textarea, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_DEFAULT);
		lv_obj_add_event_cb(rename_textarea, textarea_changed_cb, LV_EVENT_VALUE_CHANGED, this);
		lv_obj_set_x(ui_ModuleViewActionMenu, 160);
		lv_obj_set_height(ui_ModuleViewActionMenu, 240);

		lv_obj_move_foreground(ui_ModuleViewActionDeleteBut);

		lv_obj_add_event_cb(ui_ModuleViewActionBut, menu_button_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_ModuleViewActionAutopatchBut, autopatch_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_ModuleViewActionAutopatchBut, scroll_top_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_ModuleViewActionAutoKnobSet, autopatch_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_ModuleViewActionDeleteBut, delete_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_ModuleViewActionRandomBut, random_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(moduleViewActionPresetBut, preset_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_ModuleViewActionResetBut, reset_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_ModuleViewActionMidiBut, midi_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(moduleViewActionBypassBut, bypass_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(moduleViewActionRenameBut, rename_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(moduleViewActionResetNameBut, reset_name_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(moduleViewActionReplaceBut, replace_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(moduleViewActionMoveBut, move_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(moduleViewActionExpanderBut, expander_but_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(moduleViewActionSelectDisplayBut, select_display_but_cb, LV_EVENT_CLICKED, this);

		lv_group_remove_all_objs(group);

		lv_group_add_obj(group, ui_ModuleViewActionAutopatchBut);
		lv_group_add_obj(group, ui_ModuleViewActionAutoKnobSet);
		lv_group_add_obj(group, ui_ModuleViewActionRandomBut);
		lv_group_add_obj(group, ui_ModuleViewActionResetBut);
		lv_group_add_obj(group, ui_ModuleViewActionMidiBut);
		lv_group_add_obj(group, moduleViewActionPresetBut);
		lv_group_add_obj(group, moduleViewActionBypassBut);
		lv_group_add_obj(group, moduleViewActionRenameBut);
		lv_group_add_obj(group, moduleViewActionResetNameBut);
		lv_group_add_obj(group, moduleViewActionReplaceBut);
		lv_group_add_obj(group, moduleViewActionMoveBut);
		lv_group_add_obj(group, moduleViewActionExpanderBut);
		lv_group_add_obj(group, moduleViewActionSelectDisplayBut);
		lv_group_add_obj(group, ui_ModuleViewActionDeleteBut);

		lv_group_set_wrap(group, false);
	}

	void prepare_focus(lv_group_t *parent_group, unsigned module_idx, bool is_patch_playing) {
		this->module_idx = module_idx;
		this->is_patch_playing = is_patch_playing;
		base_group = parent_group;
		confirm_popup.init(lv_layer_top(), group);
		reset_name_popup.init(lv_layer_top(), base_group);

		const auto module_slug = std::string{patches.get_view_patch()->module_slugs[module_idx]};
		const auto module_name = module_slug.substr(module_slug.find_first_of(':') + 1);
		const auto slug_name = module_slug.substr(0, module_slug.find_first_of(':'));
		cur_preset_idx = 0;
		preset_path = slug_name + "/presets/" + module_name;
		presets.clear();
		preset_map.clear();

		auto populate_vector = [this](std::string fullpath, unsigned time_stamp, unsigned size, DirEntryKind type) {
			if (fullpath.length() && type == DirEntryKind::File) {
				if (auto ext_pos = fullpath.find(".vcvm"); ext_pos != std::string::npos) {
					auto slash_pos = fullpath.find_last_of('/');
					slash_pos = (slash_pos == std::string::npos) ? 0 : slash_pos + 1;
					if (fullpath[slash_pos] != '.') {
						preset_map.push_back({fullpath.substr(slash_pos, ext_pos - slash_pos), fullpath});
					}
				}
			}
		};

		if (ramdisk.foreach_dir_entry_recursive(preset_path.c_str(), populate_vector, 2)) {
			std::ranges::sort(preset_map, std::less{}, &Preset::fname);

			for (auto &p : preset_map) {
				if (p.fname.find_first_of('_') == 2) {
					// some vcv presets have an ugly 'xx_' prefix.. let's remove it
					if (isdigit(p.fname[0]) && isdigit(p.fname[1]))
						p.fname = p.fname.substr(3);
				}
				presets += p.fname + '\n';
			}
			if (presets.size()) {
				presets.pop_back(); //remove trailing '/n'
			}
			lv_enable(moduleViewActionPresetBut);
		} else {
			lv_disable(moduleViewActionPresetBut);
		}

		preset_popup.init(lv_layer_top(), group);

		expander_popup.init(lv_layer_top(), group);

		update_midi_map_text();
	}

	void back() {
		if (preset_popup.is_visible()) {
			preset_popup.hide();
		} else if (expander_popup.is_visible()) {
			expander_popup.hide();
		} else if (confirm_popup.is_visible()) {
			confirm_popup.hide();
		} else if (reset_name_popup.is_visible()) {
			reset_name_popup.hide();
		} else if (auto_map.is_visible()) {
			auto_map.hide();
		} else if (keyboard_entry.is_visible()) {
			keyboard_entry.back();
		} else if (visible) {
			hide();
		}
	}

	void hide() {
		preset_popup.hide();
		expander_popup.hide();
		confirm_popup.hide();
		reset_name_popup.hide();
		hide_menu();
	}

	// Open the Expanders popup directly (e.g. after an expander was attached in the patch view)
	void show_expanders() {
		lv_show(ui_ModuleViewActionMenu);
		lv_obj_set_x(ui_ModuleViewActionMenu, 0);
		visible = true;
		show_expander_popup();
	}

	void hide_menu() {
		if (visible) {
			DropOutToRight_Animation(ui_ModuleViewActionMenu, 0);
			auto indev = lv_indev_get_next(nullptr);
			if (indev && base_group)
				lv_indev_set_group(indev, base_group);
			visible = false;
		}
	}

	void show() {
		update_bypass_text();
		update_reset_name_visibility();
		update_select_display_button();
		lv_group_focus_obj(ui_ModuleViewActionAutopatchBut);

		if (!visible) {
			lv_show(ui_ModuleViewActionMenu);
			DropInFromLeft_Animation(ui_ModuleViewActionMenu, 0);
			auto indev = lv_indev_get_next(nullptr);
			if (indev && group)
				lv_indev_set_group(indev, group);
			visible = true;
		}
	}

	bool is_visible() {
		return visible;
	}

	bool keyboard_visible() {
		// also covers reset_name_popup which intercepts back button -- consider renaming to modal_visible()
		return keyboard_entry.is_visible() || reset_name_popup.is_visible();
	}

	bool popup_visible() {
		return preset_popup.is_visible() || expander_popup.is_visible() || confirm_popup.is_visible();
	}

	// Make the menu, or the popup it has open, the input target again
	void reactivate_group() {
		if (expander_popup.is_visible())
			expander_popup.activate();
		else if (!popup_visible())
			lv_group_activate(group);
	}

	// The module view should list its displays to choose the Idle Display from
	bool take_choose_display_request() {
		return std::exchange(choose_display_requested, false);
	}

	// The patch's Idle Display changed: the module view should refresh its list
	bool take_selected_display_changed() {
		return std::exchange(selected_display_changed, false);
	}

	void update() {
		process_delete_module();
		process_expander_actions();
		auto_map.update();
	}

private:
	void update_midi_map_text() {
		if (gui_state.midi_quick_mapping_mode) {
			lv_label_set_text(ui_ModuleViewActionMidiLabel, "\xEF\x80\x8CMIDI Assign: On");
		} else {
			lv_label_set_text(ui_ModuleViewActionMidiLabel, "MIDI Assign: Off");
		}
	}

	void process_delete_module() {
		if (delete_state == DeleteState::TryRequest) {
			patches.get_view_patch()->remove_module(module_idx);
			patch_playloader.remove_module(module_idx);

			page_list.remove_history_matching_args(PageArguments{.module_id = module_idx});
			page_list.request_new_page_no_history(PageId::PatchView,
												  PageArguments{.patch_loc_hash = patches.get_view_patch_loc_hash()});
			patches.mark_view_patch_modified();
			delete_state = DeleteState::Idle;
		}
	}

	void auto_map_all() {
		hide();
		auto_map.prepare_focus(module_idx, group);
		auto_map.map_all();
		// auto_map.show();
	}

	void auto_map_single_knobset() {
		hide();
		auto_map.prepare_focus(module_idx, group);
		auto_map.map_knobs_single_knobset();
	}

	void randomize() {
		randomizer.randomize(module_idx, patches.get_view_patch());
	}

	void reset_params() {
		reset_params_.reset(module_idx, patches.get_view_patch());
		patch_mod_queue.put(LoadModuleState{.module_id = static_cast<uint16_t>(module_idx), .data = ""});
	}

	static void menu_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		if (page->visible)
			page->hide();
		else
			page->show();
	}

	static void autopatch_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);

		if (event->target == ui_ModuleViewActionAutopatchBut)
			page->auto_map_all();
		else
			page->auto_map_single_knobset();
	}

	static void random_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		page->randomize();
	}

	static void scroll_top_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		lv_obj_scroll_to_y(ui_ModuleViewActionMenu, 0, LV_ANIM_ON);
	}

	void preset_but_cb() {
		preset_popup.show(
			[this](unsigned opt) {
				cur_preset_idx = opt;
				const auto filename = preset_map[opt].path;
				const auto preset_file_size = ramdisk.get_file_size(filename);

				auto mod_request = LoadModuleState{.module_id = static_cast<uint16_t>(module_idx)};
				mod_request.data.resize(preset_file_size);

				auto bytes_read = ramdisk.read_file(filename, mod_request.data);
				if (bytes_read == 0) {
					pr_err("Failed to read preset file\n");
				} else {
					patch_mod_queue.put(std::move(mod_request));
				}
			},
			"Presets",
			presets.c_str(),
			cur_preset_idx);
	}

	static void preset_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		page->preset_but_cb();
	}

	static void reset_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		page->reset_params();
	}

	static void delete_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);

		std::string confirm_msg =
			"Remove this module, all its mappings, and all connected cables from the patch? This cannot be undone.";

		page->confirm_popup.show(
			[page](unsigned choice) {
				if (choice == 1) {
					page->delete_state = DeleteState::TryRequest;
				}
			},
			confirm_msg.c_str(),
			"Delete");
	}

	static void midi_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);

		page->gui_state.midi_quick_mapping_mode = !page->gui_state.midi_quick_mapping_mode;
		if (page->gui_state.midi_quick_mapping_mode) {
			page->notify_queue.put({"Send a MIDI event while clicking and holding on a control to create a MIDI map.",
									Notification::Priority::Status,
									4000});
		}
		page->update_midi_map_text();
		page->hide();
	}

	void update_bypass_text() {
		bool bypassed = patches.get_view_patch()->is_module_bypassed(module_idx);
		auto *label = lv_obj_get_child(moduleViewActionBypassBut, 0);
		if (label)
			lv_label_set_text(label, bypassed ? "Bypass: On" : "Bypass: Off");
	}

	void update_reset_name_visibility() {
		auto alias = patches.get_view_patch()->get_module_alias(static_cast<uint16_t>(module_idx));
		lv_show(moduleViewActionResetNameBut, !alias.empty());
	}

	static void bypass_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);

		auto *pd = page->patches.get_view_patch();
		bool new_state = !pd->is_module_bypassed(page->module_idx);

		page->patch_mod_queue.put(
			SetModuleBypass{.module_id = static_cast<uint16_t>(page->module_idx), .bypassed = new_state});
		page->patches.mark_view_patch_modified();

		// Use new_state directly since the patch data hasn't been updated yet
		auto *label = lv_obj_get_child(page->moduleViewActionBypassBut, 0);
		if (label)
			lv_label_set_text(label, new_state ? "Bypass: On" : "Bypass: Off");
	}

	static void reset_name_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		std::string msg;
		{
			auto *pd = page->patches.get_view_patch();
			auto default_name = ModuleFactory::getModuleDisplayName(pd->module_slugs[page->module_idx]);
			msg = "Reset module name to '" + std::string{default_name} + "'?";
		}

		page->hide_menu();
		page->reset_name_popup.show(
			[page](unsigned choice) {
				if (choice == 1) {
					auto *pd = page->patches.get_view_patch();
					pd->set_module_alias(static_cast<uint16_t>(page->module_idx), "");
					page->patches.mark_view_patch_modified();
					auto display = ModuleFactory::getModuleDisplayName(pd->module_slugs[page->module_idx]);
					lv_label_set_text(ui_ElementRollerModuleName, display.data());
				}
			},
			msg.c_str(),
			"Reset");
	}

	static void textarea_changed_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		std::string_view text = lv_textarea_get_text(page->rename_textarea);
		auto *pd = page->patches.get_view_patch();
		std::string_view display =
			text.empty() ?
				(page->pending_alias.empty() ? ModuleFactory::getModuleDisplayName(pd->module_slugs[page->module_idx]) :
											   std::string_view{page->pending_alias}) :
				text;
		lv_label_set_text(ui_ElementRollerModuleName, display.data());
	}

	static void replace_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		page->hide();
		PageArguments new_args{
			.patch_loc_hash = page->patches.get_view_patch_loc_hash(),
			.module_id = static_cast<uint16_t>(page->module_idx),
			.replace_module = true,
		};
		page->page_list.request_new_page(PageId::ModuleList, new_args);
	}

	// Expanders

	std::string expander_slot_text(ExpanderSide side) {
		auto *pd = patches.get_view_patch();
		std::string text{expander_side_name(side)};
		text += ": ";

		auto conn = pd->find_expander(static_cast<uint16_t>(module_idx), side);
		if (!conn) {
			text += "none";
			return text;
		}

		auto other_id = side == ExpanderSide::Left ? conn->left_module_id : conn->right_module_id;
		text += module_display_name(*pd, other_id);

		// Keep suffixes short: the slot is narrow
		if (is_patch_playing) {
			switch (patch_playloader.expander_status(*conn)) {
				case PatchPlayer::ExpanderStatus::Active:
					// The modules are exchanging expander messages
					text += " (active)";
					break;
				case PatchPlayer::ExpanderStatus::Connected:
					break;
				case PatchPlayer::ExpanderStatus::NotConnected:
					// In the patch but not wired: not both rack modules, or the player hasn't processed it yet
					text += " (no link)";
					break;
			}
		}
		return text;
	}

	// Refresh both slots from the view patch (and the player's link status)
	void update_expander_slots() {
		auto *pd = patches.get_view_patch();
		for (auto side : {ExpanderSide::Left, ExpanderSide::Right}) {
			auto text = expander_slot_text(side);
			auto &shown = expander_slot_texts[side == ExpanderSide::Left ? 0 : 1];
			if (text != shown) {
				shown = text;
				bool filled = pd->find_expander(static_cast<uint16_t>(module_idx), side).has_value();
				expander_popup.set_slot(side, text, filled);
			}
		}
	}

	void show_expander_popup() {
		expander_slot_texts = {};
		update_expander_slots();

		expander_popup.show([this](ExpanderSide side) { expander_slot_clicked(side); },
							[this](ExpanderSide side) { expander_remove_clicked(side); });
	}

	// Called from the popup's click callbacks. Anything that changes focus
	// (another popup, a page change) is deferred to process_expander_actions()
	void expander_slot_clicked(ExpanderSide side) {
		auto *pd = patches.get_view_patch();
		auto this_id = static_cast<uint16_t>(module_idx);

		if (auto other_id = pd->find_expander_module(this_id, side))
			pending_goto_module = *other_id;
		else
			pending_attach = side;
	}

	void expander_remove_clicked(ExpanderSide side) {
		auto *pd = patches.get_view_patch();
		if (auto conn = pd->find_expander(static_cast<uint16_t>(module_idx), side))
			pending_detach = *conn;
	}

	void process_expander_actions() {
		auto this_id = static_cast<uint16_t>(module_idx);

		if (pending_attach) {
			// Free side: go pick the module to attach, like making a cable
			auto side = *pending_attach;
			pending_attach.reset();

			gui_state.new_expander = GuiState::ExpanderBeginning{.module_id = this_id, .side = side};

			auto msg = "Select the module to attach to the " + std::string{expander_side_name(side)} + " side of " +
					   module_display_name(*patches.get_view_patch(), this_id);
			notify_queue.put({msg, Notification::Priority::Status, 3000});

			hide();
			page_list.request_new_page(PageId::PatchView,
									   PageArguments{.patch_loc_hash = patches.get_view_patch_loc_hash()});
			return;
		}

		if (pending_goto_module) {
			// Filled slot: open the attached module
			auto other_id = *pending_goto_module;
			pending_goto_module.reset();

			hide();
			page_list.request_new_page(
				PageId::ModuleView,
				PageArguments{.patch_loc_hash = patches.get_view_patch_loc_hash(), .module_id = other_id});
			return;
		}

		if (pending_detach) {
			// X button on a filled slot: confirm removing it
			auto conn = *pending_detach;
			pending_detach.reset();

			auto side = conn.left_module_id == this_id ? ExpanderSide::Right : ExpanderSide::Left;
			auto other_id = side == ExpanderSide::Left ? conn.left_module_id : conn.right_module_id;
			auto msg = "Detach '" + module_display_name(*patches.get_view_patch(), other_id) + "' from the " +
					   std::string{expander_side_name(side)} + " side of this module?";

			// Close the popup so focus returns to the menu if the user cancels
			expander_popup.hide();

			confirm_popup.show(
				[this, conn](unsigned choice) {
					if (choice == 1) {
						patches.get_view_patch()->remove_expander(conn);
						patch_mod_queue.put(RemoveExpander{.conn = conn});
						reopen_expander_popup = true;
					}
				},
				msg.c_str(),
				"Detach");
			return;
		}

		if (reopen_expander_popup) {
			reopen_expander_popup = false;
			show_expander_popup();
			return;
		}

		// While the popup is open, keep it current: the player wires the connection
		// (and later sees the first message) shortly after we attach it
		if (expander_popup.is_visible())
			update_expander_slots();
	}

	// Starts re-arranging the patch view, with this module already picked up
	static void move_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		auto this_id = static_cast<uint16_t>(page->module_idx);

		page->gui_state.rearrange_request = GuiState::RearrangeRequest{.carry_module_id = this_id};
		page->hide();
		page->page_list.request_new_page(
			PageId::PatchView,
			PageArguments{.patch_loc_hash = page->patches.get_view_patch_loc_hash(), .module_id = this_id});
	}

	// Idle Display (stored in the patch as its selected display)

	void update_select_display_button() {
		auto *pd = patches.get_view_patch();
		auto info = ModuleFactory::getModuleInfo(pd->module_slugs[module_idx]);
		auto num_displays = count_fullscreen_displays(info);
		auto ss = pd->find_selected_display();

		const char *text = "";
		if (ss && ss->module_id == module_idx) {
			select_display_action = SelectDisplayAction::Remove;
			text = "\xEF\x80\x8CIdle Display: On";
		} else if (num_displays == 1) {
			select_display_action = SelectDisplayAction::Set;
			text = "Idle Display: Off";
		} else if (num_displays > 1) {
			select_display_action = SelectDisplayAction::Choose;
			text = "Idle Display: Off";
		} else {
			select_display_action = SelectDisplayAction::None;
		}

		if (auto *label = lv_obj_get_child(moduleViewActionSelectDisplayBut, 0))
			lv_label_set_text(label, text);
		lv_show(moduleViewActionSelectDisplayBut, select_display_action != SelectDisplayAction::None);
	}

	void select_display_but_cb() {
		auto *pd = patches.get_view_patch();
		auto this_id = static_cast<uint16_t>(module_idx);

		switch (select_display_action) {
			case SelectDisplayAction::Set: {
				auto info = ModuleFactory::getModuleInfo(pd->module_slugs[module_idx]);
				for (auto i = 0u; i < info.elements.size() && i < info.indices.size(); i++) {
					if (fullscreen_display(info.elements[i])) {
						pd->set_selected_display(this_id, info.indices[i].light_idx);
						patches.mark_view_patch_modified();
						notify_queue.put({selected_display_message(*pd, this_id, info.elements[i]),
										  Notification::Priority::Status,
										  2000});
						selected_display_changed = true;
						break;
					}
				}
				update_select_display_button();
			} break;

			case SelectDisplayAction::Choose:
				choose_display_requested = true;
				hide();
				break;

			case SelectDisplayAction::Remove:
				pd->clear_selected_display();
				patches.mark_view_patch_modified();
				notify_queue.put({"Idle Display removed", Notification::Priority::Status, 1500});
				selected_display_changed = true;
				update_select_display_button();
				break;

			case SelectDisplayAction::None:
				break;
		}
	}

	static void select_display_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		page->select_display_but_cb();
	}

	static void expander_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);
		page->show_expander_popup();
	}

	static void rename_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewActionMenu *>(event->user_data);

		auto *pd = page->patches.get_view_patch();
		auto alias = pd->get_module_alias(static_cast<uint16_t>(page->module_idx));

		// Show current alias (or module name) as greyed-out placeholder; don't pre-fill
		std::string_view placeholder =
			alias.empty() ? ModuleFactory::getModuleDisplayName(pd->module_slugs[page->module_idx]) : alias;
		lv_textarea_set_placeholder_text(page->rename_textarea, placeholder.data());
		lv_textarea_set_text(page->rename_textarea, "");
		lv_label_set_text(ui_ElementRollerModuleName, placeholder.data());

		page->hide_menu();
		page->pending_alias = alias;
		page->keyboard_entry.prepare_focus(lv_layer_top(), page->base_group);
		page->keyboard_entry.show_keyboard(
			page->rename_textarea,
			[page](std::string_view text) {
				auto *pd = page->patches.get_view_patch();
				// Empty text means user didn't type anything — preserve existing alias
				std::string_view actual = text.empty() ? std::string_view{page->pending_alias} : text;
				pd->set_module_alias(static_cast<uint16_t>(page->module_idx), actual);
				page->patches.mark_view_patch_modified();

				std::string_view display =
					actual.empty() ? ModuleFactory::getModuleDisplayName(pd->module_slugs[page->module_idx]) : actual;
				lv_label_set_text(ui_ElementRollerModuleName, display.data());
			},
			/*hide_field_on_dismiss=*/true);
		lv_show(page->rename_textarea);
		lv_obj_align_to(page->rename_textarea, ui_Keyboard, LV_ALIGN_OUT_TOP_MID, 0, -4);
	}

	FatFileIO &ramdisk;
	OpenPatchManager &patches;
	PageList &page_list;
	PatchPlayLoader &patch_playloader;
	PatchModQueue &patch_mod_queue;
	GuiState &gui_state;
	NotificationQueue &notify_queue;

	ConfirmPopup confirm_popup;
	ConfirmPopup reset_name_popup;

	ModuleViewAutoMapDialog auto_map;
	RandomizeParams randomizer;
	ResetParams reset_params_;

	unsigned module_idx = 0;
	bool is_patch_playing = false;
	lv_group_t *group;
	lv_group_t *base_group = nullptr;
	bool visible = false;

	lv_obj_t *moduleViewActionPresetBut;
	lv_obj_t *moduleViewActionBypassBut;
	lv_obj_t *moduleViewActionRenameBut;
	lv_obj_t *moduleViewActionResetNameBut;
	lv_obj_t *moduleViewActionReplaceBut;
	lv_obj_t *moduleViewActionMoveBut;
	lv_obj_t *moduleViewActionExpanderBut;
	lv_obj_t *moduleViewActionSelectDisplayBut;
	lv_obj_t *rename_textarea = nullptr;
	std::string pending_alias{};
	KeyboardEntry keyboard_entry;
	std::string preset_path{};
	uint16_t cur_preset_idx{};
	std::string presets{};
	std::vector<Preset> preset_map{};
	RollerPopup preset_popup{"Select Preset"};
	ExpanderPopup expander_popup;
	std::array<std::string, 2> expander_slot_texts{};
	std::optional<ExpanderSide> pending_attach{};
	std::optional<ExpanderConnection> pending_detach{};
	std::optional<uint16_t> pending_goto_module{};
	bool reopen_expander_popup = false;

	enum class SelectDisplayAction { None, Set, Choose, Remove } select_display_action = SelectDisplayAction::None;
	bool choose_display_requested = false;
	bool selected_display_changed = false;

	enum class DeleteState { Idle, TryRequest, Requested } delete_state = DeleteState::Idle;
};

} // namespace MetaModule
