#pragma once
#include "gui/elements/fullscreen_display.hh"
#include "gui/pages/base.hh"
#include "gui/pages/page_list.hh"

namespace MetaModule
{

struct FullscreenGraphicPage : PageBase {

	FullscreenGraphicPage(PatchContext info)
		: PageBase{info, PageId::FullscreenGraphic}
		, screen{lv_obj_create(NULL)}
		, display{screen, patch_playloader} {

		lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_style_opa(screen, LV_OPA_100, LV_PART_MAIN);
		lv_obj_set_style_bg_color(screen, lv_color_black(), LV_PART_MAIN);
		lv_obj_set_size(screen, 320, 240);
		lv_obj_set_style_pad_all(screen, 0, LV_PART_MAIN);
		lv_obj_set_style_border_width(screen, 0, LV_PART_MAIN);
		lv_obj_set_style_outline_width(screen, 0, LV_PART_MAIN);

		init_bg(screen);
	}

	void prepare_focus() final {
		if (!patch_is_playing(args.patch_loc_hash))
			return;

		if (!args.module_id.has_value() || !args.element_indices.has_value())
			return;

		if (args.element_indices->light_idx == ElementCount::Indices::NoElementMarker)
			return;

		if (!args.element_mm)
			return;

		auto patch = patches.get_playing_patch();
		if (!patch)
			return;

		auto [width_mm, height_mm] = *args.element_mm;
		display.show(*patch, *args.module_id, args.element_indices->light_idx, width_mm, height_mm);

		// Draw on the first update(), regardless of the throttle amount
		draw_throttle_ctr = settings.module_view.graphic_screen_throttle;
	}

	void update() final {
		if (gui_state.back_button.is_just_released()) {
			page_list.request_last_page();
		}

		// Note: show_graphic_screens is ignored, since the user explicitly opened this display
		if (display.is_showing() && ++draw_throttle_ctr >= settings.module_view.graphic_screen_throttle) {
			draw_throttle_ctr = 0;
			display.draw();
		}
	}

	void blur() final {
		// Don't keep the display: if prepare_focus() returns early next time, update()
		// would keep drawing displays the module was told to hide.
		display.clear();
	}

	bool is_showing_display() const {
		return display.is_showing();
	}

private:
	lv_obj_t *screen;
	FullscreenDisplay display;
	unsigned draw_throttle_ctr = 0;
};

} // namespace MetaModule
