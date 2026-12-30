#pragma once
#include "CoreModules/moduleFactory.hh"
#include "gui/dyn_display_drawer.hh"
#include "patch/patch_data.hh"
#include "patch_play/patch_playloader.hh"
#include <cmath>
#include <memory>

namespace MetaModule
{

// Draws one graphic display of a module in the playing patch, scaled to fill the parent object
class FullscreenDisplay {
	static constexpr unsigned ScreenWidth = 320;
	static constexpr unsigned ScreenHeight = 240;

public:
	FullscreenDisplay(lv_obj_t *parent, PatchPlayLoader &patch_playloader)
		: patch_playloader{patch_playloader}
		, parent{parent}
		, canvas{lv_canvas_create(parent)}
		, base_canvas{lv_canvas_create(parent)} {

		lv_obj_clear_flag(canvas, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_style_bg_color(canvas, lv_color_black(), LV_PART_MAIN);
		lv_obj_set_style_bg_opa(canvas, LV_OPA_100, LV_PART_MAIN);

		lv_obj_set_size(base_canvas, 1, 1);
		lv_obj_add_flag(base_canvas, LV_OBJ_FLAG_HIDDEN);
	}

	// `patch` must be the playing patch
	void show(PatchData const &patch, unsigned module_id, unsigned light_idx, float width_mm, float height_mm) {
		clear();

		const float ratio = width_mm / height_mm;
		const float screen_ratio = (float)ScreenWidth / ScreenHeight;
		uint16_t w = (ratio >= screen_ratio) ? ScreenWidth : std::round(ScreenHeight * ratio);
		uint16_t h = (ratio <= screen_ratio) ? ScreenHeight : std::round(ScreenWidth / ratio);

		lv_obj_set_size(canvas, w, h);
		lv_obj_align(canvas, LV_ALIGN_CENTER, 0, 0);
		lv_obj_refr_size(canvas);
		lv_obj_update_layout(canvas);

		drawer = std::make_unique<DynamicDisplayDrawer>(patch_playloader, module_id);
		add_base_module(patch, module_id);
		drawer->add_display(light_idx, width_mm, height_mm, canvas);

		draw_on_next_update = true;
	}

	// Call this on every GUI update: it draws once every `throttle` calls.
	// The first call after show() always draws.
	void draw(unsigned throttle) {
		if (!drawer)
			return;

		if (++throttle_ctr < throttle && !draw_on_next_update)
			return;
		throttle_ctr = 0;
		draw_on_next_update = false;

		if (!prepared) {
			drawer->prepare(parent);
			prepared = true;
		}
		drawer->draw();
	}

	// Releases the module's display and frees the buffers
	void clear() {
		drawer.reset();
		prepared = false;
	}

	bool is_showing() const {
		return drawer != nullptr;
	}

private:
	// Some modules update their displays when the module itself is stepped
	void add_base_module(PatchData const &patch, unsigned module_id) {
		if (module_id >= patch.module_slugs.size())
			return;

		auto const &info = ModuleFactory::getModuleInfo(patch.module_slugs[module_id]);

		for (auto i = 0u; auto const &el : info.elements) {
			if (auto *graphic = std::get_if<DynamicGraphicDisplay>(&el); graphic && graphic->full_module)
				drawer->add_display(info.indices[i].light_idx, 0, 0, base_canvas);
			i++;
		}
	}

	PatchPlayLoader &patch_playloader;
	lv_obj_t *parent;
	lv_obj_t *canvas;
	lv_obj_t *base_canvas;
	std::unique_ptr<DynamicDisplayDrawer> drawer{};
	bool prepared = false;
	bool draw_on_next_update = false;
	unsigned throttle_ctr = 0;
};

} // namespace MetaModule
