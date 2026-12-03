#pragma once
#include "gui/fonts/ui_fonts.hh"
#include "gui/ui_scale.h"
#include "CoreModules/moduleFactory.hh"
#include "console/pr_dbg.hh"
#include "gui/helpers/lv_helpers.hh"
#include "gui/helpers/roller_hover_text.hh"
#include "gui/module_menu/base_plugin_menu.hh"
#include "gui/module_menu/native_plugin_menu.hh"
#include "gui/module_menu/vcv_plugin_menu.hh"
#include "gui/pages/slider_popup.hh"
#include "gui/slsexport/meta5/ui.h"
#include "patch_play/patch_playloader.hh"
#include <functional>

namespace MetaModule
{

struct PluginModuleMenu {
	PluginModuleMenu(PatchPlayLoader &patch_playloader)
		: roller_hover(ui_ElementRollerPanel, ui_ModuleViewExtraMenuRoller)
		, patch_playloader{patch_playloader} {
		lv_hide(roller);
		lv_obj_add_event_cb(roller, roller_click_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(roller, roller_scrolled_cb, LV_EVENT_KEY, this);
		lv_obj_remove_style(roller, nullptr, LV_STATE_EDITED);
		lv_obj_remove_style(roller, nullptr, LV_STATE_FOCUS_KEY);

		auto roller_label = lv_obj_get_child(roller, 0);
		lv_label_set_recolor(roller_label, true);

		lv_obj_set_style_text_font(roller, font_medium_bold, LV_PART_MAIN);
		lv_obj_set_style_text_font(roller, font_medium_bold, LV_PART_SELECTED);

		lv_obj_set_style_text_color(roller, lv_color_hex(0xFFFFFF), LV_STATE_DEFAULT);
		lv_obj_set_style_text_opa(roller, 255, LV_STATE_DEFAULT);

		auto hover_label = lv_obj_get_child(roller_hover.get_cont(), 0);
		lv_obj_set_style_text_font(hover_label, font_medium_bold, LV_PART_MAIN);
		lv_obj_set_style_text_color(hover_label, lv_color_hex(0xFFFFFF), LV_STATE_DEFAULT);

		lv_obj_set_x(roller_hover.get_cont(), ui_px(6));
		lv_obj_set_width(roller_hover.get_cont(), lv_pct(100));
		lv_obj_set_style_pad_left(hover_label, ui_px(10), 0);
		lv_obj_set_style_pad_right(hover_label, ui_px(10), 0);
	}

	bool create_options_menu(std::string_view slug, unsigned this_module_id) {
		if (plugin_menu) {
			pr_err("Error: Plugin menu was not deleted\n");
		}

		if (auto rack_module = patch_playloader.get_plugin_module<rack::engine::Module>(this_module_id)) {
			plugin_menu = std::make_unique<RackModuleMenu>(rack_module->module_widget);
			return populate_menu_items() > 0;

		} else if (auto native_module = patch_playloader.get_plugin_module<CoreProcessor>(this_module_id)) {
			if (auto handlers = ModuleFactory::getContextMenu(slug)) {
				plugin_menu = std::make_unique<NativeModuleMenu>(native_module, handlers);
				return populate_menu_items() > 0;
			}
		}

		return false;
	}

	void show() {
		// Rebuild the menu from the module's current state: anything might have changed
		// since it was last built (e.g. a file was chosen in the file browser)
		if (plugin_menu)
			plugin_menu->close();

		populate_menu_items();

		auto ht = lv_obj_get_height(ui_ElementRollerButtonCont);
		lv_obj_set_height(ui_ModuleViewExtraMenuRoller, LV_VER_RES - ht);

		lv_roller_set_selected(roller, 0, LV_ANIM_OFF);
		lv_show(roller);
		lv_group_focus_obj(roller);
		if (auto *group = static_cast<lv_group_t *>(lv_obj_get_group(roller)))
			lv_group_set_editing(group, true);
		lv_event_send(roller, LV_EVENT_PRESSED, nullptr);

		roller_hover.hide();

		visible = true;
		should_close = false;
	}

	void hide() {
		if (visible) {
			lv_hide(roller);
			roller_hover.hide();
			visible = false;
			should_close = false;
		}
	}

	void blur() {
		if (plugin_menu) {
			plugin_menu->close();
			plugin_menu.reset();
		}
	}

	void back_event() {
		if (slider_popup.is_visible()) {
			slider_popup.back();
			close_slider_popup();
			return;
		}

		if (visible) {
			plugin_menu->back_event();

			if (plugin_menu->is_done())
				should_close = true;
			else
				populate_menu_items();
		}
	}

	void update() {
		if (!slider_popup.is_visible()) {
			roller_hover.update();
		} else {
			roller_hover.hide();
		}
	}

	bool wants_to_close() {
		return should_close;
	}

	void click(unsigned idx) {
		// First item is "< Back"
		if (idx == 0) {
			back_event();
			return;
		}

		if (auto slider_edit = plugin_menu->click_item(idx - 1)) {
			roller_hover.hide();
			slider_popup.show(
				[this](float scaled_value) { slider_popup.update_label(plugin_menu->set_slider_value(scaled_value)); },
				[this]() {
					close_slider_popup();
					roller_hover.force_redraw();
				},
				slider_edit->label,
				slider_edit->scaled_value,
				static_cast<lv_group_t *>(lv_obj_get_group(roller)));
		} else {
			refresh_menu_items();
		}
	}

private:
	void close_slider_popup() {
		plugin_menu->end_slider_edit();
		refresh_menu_items();
	}

	unsigned populate_menu_items() {
		std::string opts = LV_SYMBOL_LEFT + std::string(" Back\n");

		std::vector<std::string> item_strings;

		if (plugin_menu) {
			item_strings = plugin_menu->get_items();
			for (auto const &item : item_strings) {
				opts += item + "\n";
			}
		} else {
			pr_err("plugin_menu not created\n");
		}

		// Remove final /n
		if (opts.length() > 0)
			opts.pop_back();

		lv_roller_set_options(roller, opts.c_str(), LV_ROLLER_MODE_NORMAL);

		return item_strings.size();
	}

	// Same as populate_menu_items() but keeps current selection
	void refresh_menu_items() {
		auto cur_idx = lv_roller_get_selected(roller);
		auto num_items = populate_menu_items() + 1; // +1 for "< Back" item
		if (cur_idx < num_items)
			lv_roller_set_selected(roller, cur_idx, LV_ANIM_OFF);
	}

	static void roller_click_cb(lv_event_t *event) {
		auto page = static_cast<PluginModuleMenu *>(event->user_data);
		auto idx = lv_roller_get_selected(page->roller);

		page->click(idx);

		// keep editing focus on roller after clicking it
		lv_group_focus_obj(page->roller);
		if (auto *group = static_cast<lv_group_t *>(lv_obj_get_group(page->roller)))
			lv_group_set_editing(group, true);
		lv_event_send(page->roller, LV_EVENT_PRESSED, nullptr);

		// index might be the same, but content probably changed
		// page->roller_hover.force_redraw();
	}

	static void roller_scrolled_cb(lv_event_t *event) {
		auto page = static_cast<PluginModuleMenu *>(event->user_data);
		page->roller_hover.hide();
	}

	std::unique_ptr<BasePluginModuleMenu> plugin_menu;

	lv_obj_t *const roller = ui_ModuleViewExtraMenuRoller;

	RollerHoverText roller_hover;
	SliderPopup slider_popup;
	PatchPlayLoader &patch_playloader;

	bool visible = false;
	bool should_close = false;
};

} // namespace MetaModule
