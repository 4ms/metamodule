#pragma once
#include "gui/elements/fullscreen_display.hh"
#include "gui/helpers/lv_helpers.hh"
#include "gui/helpers/idle_display.hh"

namespace MetaModule
{

// Shows the patch's Idle Display on top of everything else. The page underneath stays as it is:
// its focus, scroll position, menus and dialogs are not touched.
// A module can only draw a display in one place at a time, so the page must release its
// displays before show() and can have them back after hide(): see PageBase::suspend_displays()
class IdleDisplayOverlay {
public:
	IdleDisplayOverlay(PatchPlayLoader &patch_playloader)
		: cont{lv_obj_create(lv_layer_sys())}
		, display{cont, patch_playloader} {

		lv_obj_set_size(cont, lv_pct(100), lv_pct(100));
		lv_obj_set_align(cont, LV_ALIGN_CENTER);
		lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_style_bg_color(cont, lv_color_black(), LV_PART_MAIN);
		lv_obj_set_style_bg_opa(cont, LV_OPA_100, LV_PART_MAIN);
		lv_obj_set_style_border_width(cont, 0, LV_PART_MAIN);
		lv_obj_set_style_outline_width(cont, 0, LV_PART_MAIN);
		lv_obj_set_style_pad_all(cont, 0, LV_PART_MAIN);
		lv_obj_set_style_radius(cont, 0, LV_PART_MAIN);
		lv_hide(cont);
	}

	// `patch` must be the playing patch
	void show(PatchData const &patch, ResolvedIdleDisplay const &idle_display) {
		shown = idle_display;
		display.show(patch,
					 idle_display.module_id,
					 idle_display.indices.light_idx,
					 idle_display.width_mm,
					 idle_display.height_mm);

		// Don't spend time rendering the page underneath whenever the display changes
		if (!covered_screen) {
			covered_screen = lv_scr_act();
			lv_hide(covered_screen);
		}

		lv_obj_move_foreground(cont);
		lv_show(cont);
	}

	void hide() {
		display.clear();
		lv_hide(cont);

		if (covered_screen) {
			lv_show(covered_screen);
			covered_screen = nullptr;
		}
	}

	void draw(unsigned throttle) {
		display.draw(throttle);
	}

	bool is_visible() const {
		return display.is_showing();
	}

	bool is_showing(ResolvedIdleDisplay const &idle_display) const {
		return is_visible() && shown.module_id == idle_display.module_id &&
			   shown.indices.light_idx == idle_display.indices.light_idx;
	}

private:
	lv_obj_t *cont;
	FullscreenDisplay display;
	ResolvedIdleDisplay shown{};
	lv_obj_t *covered_screen = nullptr;
};

} // namespace MetaModule
