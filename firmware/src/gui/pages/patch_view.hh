#pragma once
#include "delay.hh"
#include "CoreModules/elements/element_counter.hh"
#include "gui/dyn_display.hh"
#include "gui/elements/map_ring_animate.hh"
#include "gui/elements/module_drawer.hh"
#include "gui/elements/redraw.hh"
#include "gui/elements/redraw_display.hh"
#include "gui/elements/redraw_light.hh"
#include "gui/helpers/load_meter.hh"
#include "gui/helpers/lv_helpers.hh"
#include "gui/helpers/module_name.hh"
#include "gui/pages/base.hh"
#include "gui/pages/cable_drawer.hh"
#include "gui/pages/confirm_popup.hh"
#include "gui/pages/description_panel.hh"
#include "gui/pages/hscroll_bar.hh"
#include "gui/pages/make_cable.hh"
#include "gui/pages/make_expander.hh"
#include "gui/pages/module_layout.hh"
#include "gui/pages/module_rearrange.hh"
#include "gui/pages/page_list.hh"
#include "gui/pages/patch_view_file_menu.hh"
#include "gui/pages/patch_view_settings_menu.hh"
#include "gui/styles.hh"
#include "pr_dbg.hh"
#include "util/countzip.hh"
#include <cmath>
#include <utility>

namespace MetaModule
{

struct PatchViewPage : PageBase {
	PatchViewPage(PatchContext info, FileSaveDialog &file_save_dialog)
		: PageBase{info, PageId::PatchView}
		, base(ui_PatchViewPage)
		, modules_cont(create_rack_container(ui_ModulesPanel))
		, cable_drawer{modules_cont, drawn_elements}
		, page_settings{settings.patch_view}
		, settings_menu{settings.patch_view, gui_state}
		, desc_panel{patch_playloader,
					 patches,
					 settings.patch_suggested_audio,
					 patch_mod_queue,
					 metaparams,
					 settings.patch_view,
					 page_list,
					 args}
		, file_menu{patch_playloader,
					patch_storage,
					patches,
					file_save_dialog,
					notify_queue,
					page_list,
					gui_state,
					settings,
					info.plugin_manager,
					missing_plugins}
		, map_ring_display{settings.patch_view} {

		lv_obj_set_style_pad_all(ui_ModulesPanel, 0, LV_PART_MAIN);
		init_bg(base);
		lv_group_set_editing(group, false);

		// Only ask the player about poly channels when the viewed patch is the playing patch
		cable_drawer.set_channel_lookup([this](Jack out, Jack in) -> unsigned {
			return is_patch_playloaded ? patch_playloader.num_poly_cable_channels(out, in) : 0;
		});

		lv_obj_add_event_cb(ui_PlayButton, playbut_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_AddButton, add_module_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_KnobButton, knob_button_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_InfoButton, desc_open_cb, LV_EVENT_CLICKED, this);

		// Scroll to top when focussing on a button
		lv_obj_add_event_cb(ui_PlayButton, button_focussed_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_SaveButton, button_focussed_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_InfoButton, button_focussed_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_KnobButton, button_focussed_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_SettingsButton, button_focussed_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_AddButton, button_focussed_cb, LV_EVENT_FOCUSED, this);

		lv_obj_add_event_cb(ui_PatchViewPage, scroll_end_cb, LV_EVENT_SCROLL, this);
		lv_obj_add_event_cb(ui_ModulesPanel, scroll_end_cb, LV_EVENT_SCROLL, this);

		desc_panel.hide();

		lv_label_set_text(ui_ModuleName, "");
		lv_hide(ui_ModuleName);

		load_meter = create_load_meter(ui_PatchViewPage);
	}

	void prepare_focus() override {
		is_ready = false;

		if (args.patch_loc_hash.value_or(PatchLocHash{}) == PatchLocHash{}) {
			pr_err("Error: Tried to load PatchView with no patch\n");
			return;
		}

		is_patch_playloaded = patch_is_playing(args.patch_loc_hash);

		update_audio_meter(is_patch_playloaded, metaparams, patch_playloader, settings.patch_view, load_meter);

		if (is_patch_playloaded && !patch_playloader.is_audio_muted()) {
			lv_obj_add_state(ui_PlayButton, LV_STATE_USER_2);
		} else {
			lv_obj_clear_state(ui_PlayButton, LV_STATE_USER_2);
		}

		bool needs_refresh = false;

		if (gui_state.force_redraw_patch)
			needs_refresh = true;
		if (patch_revision != patches.get_view_patch_modification_count())
			needs_refresh = true;
		if (displayed_patch_loc_hash != args.patch_loc_hash) {
			needs_refresh = true;
			gui_state.midi_quick_mapping_mode = false;
		}

		file_change_poll.force_next_poll(); // avoid 500ms delay before refreshing the patch
		poll_patch_file_changed();

		if (patch_file_timestamp != patches.get_view_patch_timestamp()) {
			needs_refresh = true;
		}

		if (drawn_elements_revision != ModuleFactory::getElementsRevision())
			needs_refresh = true;

		if (!needs_refresh) {
			is_ready = true;
			watch_modules();
			update_map_ring_style();

			if (args.module_id) {
				auto canvas = std::ranges::find_if(module_canvases, [module_id = args.module_id](lv_obj_t *canv) {
					return module_id == *(static_cast<uint32_t *>(lv_obj_get_user_data(canv)));
				});
				if (canvas != module_canvases.end()) {
					lv_obj_scroll_to_view_recursive(*canvas, LV_ANIM_ON);
				}
			}
			return;
		}

		gui_state.force_redraw_patch = false;

		// Prepare the knobset menu with the actively playing patch's knobset
		if (is_patch_playloaded)
			active_knobset = page_list.get_active_knobset();

		else {
			// Check is this is a newly viewed patch (not the last patch we viewed)
			if (displayed_patch_loc_hash != args.patch_loc_hash) {
				// Reset to first knobset
				args.view_knobset_id = 0;
			}
			active_knobset = args.view_knobset_id.value_or(0);
		}

		if (args.patch_loc_hash)
			displayed_patch_loc_hash = args.patch_loc_hash.value();

		patch_revision = patches.get_view_patch_modification_count();

		redraw_patch();
	}

	// The rack container scrolls horizontally only, and the whole screen scrolls vertically only
	// This keeps the button bar from scrolling left/right if the rack is wider than the screen.
	static lv_obj_t *create_rack_container(lv_obj_t *viewport) {
		lv_obj_add_flag(viewport, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_scroll_dir(viewport, LV_DIR_HOR);
		lv_obj_set_scrollbar_mode(viewport, LV_SCROLLBAR_MODE_ACTIVE);
		lv_obj_set_style_pad_row(viewport, 0, LV_PART_MAIN);
		lv_obj_set_style_pad_column(viewport, 0, LV_PART_MAIN);
		lv_obj_set_style_pad_right(viewport, 2, LV_PART_MAIN);
		lv_obj_set_style_bg_opa(viewport, LV_OPA_0, LV_PART_MAIN);

		auto rack = lv_obj_create(viewport);
		lv_obj_clear_flag(rack,
						  LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK | LV_OBJ_FLAG_CLICK_FOCUSABLE |
							  LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SNAPPABLE | LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_style_bg_opa(rack, LV_OPA_100, LV_PART_MAIN);
		lv_obj_set_style_bg_color(rack, lv_color_hex(0x222222), LV_PART_MAIN);
		lv_obj_set_style_border_width(rack, 0, LV_PART_MAIN);
		lv_obj_set_style_radius(rack, 0, LV_PART_MAIN);
		lv_obj_set_style_pad_all(rack, 2, LV_PART_MAIN);
		return rack;
	}

	// The module graphics are rasterized at a fixed size and the rack wraps at a fixed
	// width, so a change to either means the whole patch has to be drawn again
	struct RackLayout {
		unsigned view_height_px;
		bool auto_layout;
		bool auto_width;
		unsigned width_hp;
		bool operator==(RackLayout const &) const = default;
	};

	RackLayout rack_layout() const {
		return {page_settings.view_height_px,
				page_settings.auto_layout,
				page_settings.auto_rack_width,
				page_settings.rack_width_hp};
	}

	lv_coord_t rack_width_px() const {
		if (page_settings.auto_rack_width)
			return RackSize::ViewWidthPx;

		// Round up: faceplate images are their ideal width rounded to whole pixels, so a rack
		// rounded down could come up a fraction short of holding its full complement of modules
		auto px = page_settings.rack_width_hp * RackSize::px_per_hp(page_settings.view_height_px);
		return (lv_coord_t)std::ceil(px);
	}

	// Sizes the rack around whatever arrange_modules() worked out. Fit-to-screen only holds
	// while we are the ones doing the layout: a patch's own positions can run wider than the
	// screen, and then the rack has to be big enough to hold them.
	void fit_rack_container() {
		// Anything that fits on screen just fills it, so the rack looks the same however it was
		// laid out. Only a rack that runs wider than the screen gets an explicit width.
		if (arranged_width <= (lv_coord_t)RackSize::ViewWidthPx)
			lv_obj_set_width(modules_cont, lv_pct(100));
		else
			lv_obj_set_width(modules_cont, arranged_width + 2);

		lv_obj_set_height(modules_cont, arranged_height + BottomMarginPx);

		// Only allow panning sideways when there is something off-screen to pan to
		auto scrolls_sideways = arranged_width > (lv_coord_t)RackSize::ViewWidthPx;
		lv_obj_set_scroll_dir(ui_ModulesPanel, scrolls_sideways ? LV_DIR_HOR : LV_DIR_NONE);
		if (!scrolls_sideways)
			lv_obj_scroll_to_x(ui_ModulesPanel, 0, LV_ANIM_OFF);

		lv_obj_refr_size(modules_cont);
	}

	void redraw_patch() {
		drawn_rack_layout = rack_layout();
		drawn_elements_revision = ModuleFactory::getElementsRevision();

		// The canvases are about to be re-created
		rearranging.reset();

		lv_group_remove_all_objs(group);
		lv_group_set_editing(group, false);

		clear();

		lv_hide(modules_cont);

		patch = patches.get_view_patch();

		if (!patch) {
			pr_err("view patch is null\n");
			return;
		}

		if (patch->patch_name.length() == 0)
			return;

		update_title_bar();

		module_canvases.reserve(patch->module_slugs.size());
		module_ids.reserve(patch->module_slugs.size());

		// Re-populating the group re-focusses a toolbar button, which would otherwise
		// close any open menu (see button_focussed_cb)
		is_redrawing = true;

		lv_group_add_obj(group, ui_PlayButton);
		lv_group_add_obj(group, ui_InfoButton);
		lv_group_add_obj(group, ui_KnobButton);
		lv_group_add_obj(group, ui_AddButton);
		lv_group_add_obj(group, ui_SaveButton);
		lv_group_add_obj(group, ui_SettingsButton);

		lv_show(modules_cont);

		draw_modules();

		is_ready = true;

		watch_modules();

		highlighted_module_id = std::nullopt;
		highlighted_module_obj = nullptr;
		update_map_ring_style();

		fit_rack_container();
		scroll_to_initial_view();
		hscroll_bar.show();

		// A little slack past the rack on each axis so cables to edge jacks aren't clipped
		cable_drawer.set_size(lv_obj_get_width(modules_cont) + 12, arranged_height + BottomMarginPx);
		cable_drawer.set_module_height(page_settings.view_height_px);

		update_cable_style(true);

		settings_menu.prepare_focus(group);
		file_menu.prepare_focus(group);
		rearrange_confirm.init(lv_layer_top(), group);

		patch = patches.get_view_patch();
		desc_panel.prepare_focus(group);

		is_redrawing = false;

		// missing_plugin_popup.init(ui_PatchViewPage, group);

		dyn_module_idx = 0;
		// FIXME: is this needed here?
		//dynamic_elements_prepared = false;
		update_graphic_throttle_setting();
	}

	lv_coord_t row_pitch_px() const {
		return page_settings.view_height_px + RowGapPx;
	}

	// The position a patch stores is in grid units: x in HP, y in whole rows
	ModuleLayout::Coord to_px(ModulePosition const &pos) const {
		auto x = std::lround(pos.x * RackSize::px_per_hp(page_settings.view_height_px));
		return {(int32_t)x, (int32_t)pos.y * row_pitch_px()};
	}

	std::optional<ModuleLayout::Coord> wanted_position(uint32_t module_idx) const {
		if (page_settings.auto_layout)
			return {};

		for (auto const &pos : patch->module_positions) {
			if (pos.module_id == module_idx)
				return to_px(pos);
		}
		return {};
	}

	// Arranges every drawn module and moves it into place. Returns how many wouldn't fit.
	unsigned arrange_modules() {
		std::vector<ModuleLayout::Box> boxes;
		boxes.reserve(module_canvases.size());

		for (auto *canvas : module_canvases) {
			lv_obj_refr_size(canvas);

			// module_ids has an entry for every module in the patch, but module_canvases only
			// for the ones actually drawn, so they don't line up -- the canvas carries a
			// pointer to its own id (set in draw_modules)
			auto *id = static_cast<uint32_t *>(lv_obj_get_user_data(canvas));

			boxes.push_back({.width = lv_obj_get_width(canvas),
							 .height = (int32_t)page_settings.view_height_px,
							 .wanted = id ? wanted_position(*id) : std::nullopt});
		}

		// Auto layout wraps at whatever width the user picked. With the patch's own positions
		// the modules may already spread wider than that, so leftovers get the same room.
		int32_t bound = rack_width_px();
		if (!page_settings.auto_layout) {
			for (auto const &box : boxes) {
				if (box.wanted)
					bound = std::max(bound, box.wanted->x + box.width);
			}
		}

		// Normalizing while re-arranging would slide every module over whenever the top-left one moved
		auto layout =
			ModuleLayout::arrange(boxes, bound, row_pitch_px(), !page_settings.auto_layout, !rearranging.has_value());
		arranged_positions = layout.positions;

		topleft_module = nullptr;
		ModuleLayout::Coord topleft{};

		for (auto [i, canvas] : enumerate(module_canvases)) {
			if (auto at = layout.positions[i]) {
				lv_obj_set_pos(canvas, at->x, at->y);
				lv_show(canvas);

				if (!topleft_module || at->y < topleft.y || (at->y == topleft.y && at->x < topleft.x)) {
					topleft_module = canvas;
					topleft = *at;
				}
			} else {
				// Nowhere to put it: keep it out of the way rather than stacked at 0,0
				lv_hide(canvas);
			}
		}

		arranged_width = std::max<lv_coord_t>(layout.width, rack_width_px());
		arranged_height = layout.height;
		return layout.num_unplaced;
	}

	// Turning the encoder goes through the modules in reading order (left to right, top to bottom),
	// not patch order. Modules that didn't fit on the canvas are left out.
	void add_modules_to_group() {
		std::vector<size_t> order;
		for (auto i = 0u; i < module_canvases.size() && i < arranged_positions.size(); i++) {
			if (arranged_positions[i])
				order.push_back(i);
		}

		std::ranges::sort(order, [this](size_t a, size_t b) {
			auto const &pa = *arranged_positions[a];
			auto const &pb = *arranged_positions[b];
			return pa.y != pb.y ? pa.y < pb.y : pa.x < pb.x;
		});

		for (auto i : order)
			lv_group_add_obj(group, module_canvases[i]);
	}

	void draw_modules() {
		auto module_drawer = ModuleDrawer{modules_cont, page_settings.view_height_px};

		auto canvas_buf = std::span<lv_color_t>{page_pixel_buffer};
		initial_selected_module = nullptr;

		unsigned modules_skipped_for_size = 0;
		std::string modules_skipped_slugs;

		for (auto [module_idx, slug] : enumerate(patch->module_slugs)) {
			module_ids.push_back(module_idx);

			auto [faceplate, width] = module_drawer.read_faceplate(slug);
			if (faceplate.size() == 0 || width == 0)
				continue; // file not found or corrupted, ignore this

			if ((width * page_settings.view_height_px) > canvas_buf.size()) {
				modules_skipped_for_size++;
				if (modules_skipped_for_size < 6) {
					modules_skipped_slugs.append(slug.c_str());
					modules_skipped_slugs.append(", ");
				} else if (modules_skipped_for_size == 6) {
					modules_skipped_slugs.append("and others ");
				}
				continue;
			}

			auto canvas = module_drawer.draw_faceplate(faceplate, width, canvas_buf);
			if (!canvas)
				continue;

			module_drawer.draw_mapped_elements(
				*patch, module_idx, active_knobset, canvas, drawn_elements, is_patch_playloaded);

			// Increment the buffer
			lv_obj_refr_size(canvas);
			canvas_buf = canvas_buf.subspan(lv_obj_get_width(canvas) * page_settings.view_height_px);

			module_canvases.push_back(canvas);
			style_module(canvas);
			if (patch->is_module_bypassed(module_idx))
				lv_obj_set_style_opa(canvas, LV_OPA_50, LV_PART_MAIN);

			// Give the callback access to the module_idx:
			lv_obj_set_user_data(canvas, (void *)(&module_ids[module_ids.size() - 1]));
			lv_obj_add_event_cb(canvas, module_click_cb, LV_EVENT_CLICKED, (void *)this);
			lv_obj_add_event_cb(canvas, module_focus_cb, LV_EVENT_FOCUSED, (void *)this);
			lv_obj_add_event_cb(canvas, module_key_cb, LV_EVENT_KEY, (void *)this);
			lv_obj_add_flag(canvas, LV_OBJ_FLAG_SCROLL_ON_FOCUS);

			if (args.module_id.has_value()) {
				if (args.module_id.value() == module_idx) {
					initial_selected_module = canvas;
				}
			}
		}

		auto modules_skipped_for_space = arrange_modules();
		add_modules_to_group();

		if (is_patch_playloaded) {
			redraw_all_params(drawn_elements, [this](uint16_t module_idx, uint16_t param_idx) {
				return patch_playloader.param_value(module_idx, param_idx);
			});
		}

		raise_mapped_params(drawn_elements);

		if (modules_skipped_for_size) {
			std::string msg = "Not displaying: " + modules_skipped_slugs + "because graphics buffer is full";
			notify_queue.put({msg, Notification::Priority::Info, 4000});
		}

		if (modules_skipped_for_space) {
			std::string msg = "Not displaying " + std::to_string(modules_skipped_for_space) +
							  " module(s): no room left on the canvas";
			notify_queue.put({msg, Notification::Priority::Info, 4000});
		}

		if (initial_selected_module)
			lv_group_focus_obj(initial_selected_module);
	}

	// Has to run after fit_rack_container(), or there is nothing to scroll within yet
	void scroll_to_initial_view() {
		lv_obj_refr_size(base);
		lv_obj_refr_pos(base);
		lv_obj_update_layout(modules_cont);

		// A patch can put its first module well away from the origin, and scrolling to the top
		// left would then open onto empty canvas
		auto *show = initial_selected_module ? initial_selected_module : topleft_module;

		if (show)
			lv_obj_scroll_to_view_recursive(show, LV_ANIM_OFF);
		else
			lv_obj_scroll_to_y(base, 0, LV_ANIM_OFF);
	}

	void redraw_map_rings() {
		for (auto &drawn_el : drawn_elements) {
			auto &gui_el = drawn_el.gui_element;

			if (gui_el.count.num_params > 0 && gui_el.map_ring) {
				lv_obj_del(gui_el.map_ring);
				gui_el.map_ring = nullptr;
			}
		}

		for (auto &drawn_el : drawn_elements) {
			auto knobset = active_knobset;
			auto module_id = drawn_el.gui_element.module_idx;
			auto canvas = lv_obj_get_parent(drawn_el.gui_element.obj);

			ModuleDrawer{modules_cont, page_settings.view_height_px}.draw_mapped_ring(
				*patch, module_id, knobset, canvas, drawn_el);
		}

		raise_mapped_params(drawn_elements);

		update_map_ring_style();
	}

	void release_displays() override {
		dyn_draws.clear();
		dynamic_elements_prepared = false;
	}

	void blur() override {
		if (rearranging) {
			// The group is set up for re-arranging, so make sure it gets rebuilt next time
			rearranging.reset();
			lv_group_set_editing(group, false);
			for (auto *canvas : module_canvases)
				lv_obj_clear_state(canvas, RearrangingState);
			patch_revision = 0xFFFFFFFF;
		}

		settings_menu.hide();
		desc_panel.hide();
		file_menu.hide();
		params.text_displays.stop_watching_all();

		release_displays();

		lv_hide(load_meter);
		hscroll_bar.hide();
	}

	void update() override {

		bool last_is_patch_playloaded = is_patch_playloaded;

		lv_show(ui_SaveButtonRedDot, patches.get_view_patch_modification_count() > 0);

		patch = patches.get_view_patch();

		is_patch_playloaded = patch_is_playing(displayed_patch_loc_hash);

		// Zoom or rack width changed in the settings menu. Unlike gui_state.force_redraw_patch
		// this keeps the settings menu open, so the sliders give live feedback.
		if (drawn_rack_layout != rack_layout()) {
			// dyn_draws point into the module canvases that redraw_patch() is about to delete
			release_displays();
			redraw_patch();
			return;
		}

		// Playing a patch can re-populate the elements of the modules in it
		if (is_ready && drawn_elements_revision != ModuleFactory::getElementsRevision()) {
			redraw_outdated_elements();
		}

		if (gui_state.rearrange_request && is_ready) {
			auto carry_id = gui_state.rearrange_request->carry_module_id;
			gui_state.rearrange_request.reset();
			request_rearrange(carry_id);
		}

		// Compact Layout was just turned off, and the patch re-drawn with its stored positions
		if (pending_rearrange && is_ready && !page_settings.auto_layout) {
			auto carry_id = *pending_rearrange;
			pending_rearrange.reset();
			enter_rearrange(carry_id);
		}

		if (rearranging)
			update_rearrange();

		// Taken unconditionally: `||` would short-circuit past it whenever the play state
		// changed too, and the edit would go unapplied
		auto display_changed = settings_menu.take_display_changed();

		if (is_patch_playloaded != last_is_patch_playloaded || display_changed) {
			update_map_ring_style();
			update_cable_style();
			update_graphic_throttle_setting();
			watch_modules();
			update_title_bar();
		}

		if (is_patch_playloaded != last_is_patch_playloaded) {
			args.view_knobset_id = active_knobset;
			page_list.set_active_knobset(active_knobset);
			patch_mod_queue.put(ChangeKnobSet{active_knobset});
			redraw_map_rings();
			update_title_bar();
		}

		if (is_patch_playloaded && active_knobset != page_list.get_active_knobset()) {
			args.view_knobset_id = page_list.get_active_knobset();
			active_knobset = page_list.get_active_knobset();
			redraw_map_rings();
			update_title_bar();
		}

		if (gui_state.force_redraw_patch) {
			blur();
			prepare_focus();

			// Preserve the currently selected module, so we can restore that after redrawing
			// if (auto obj = lv_group_get_focused(group)) {
			// 	if (std::ranges::find(module_canvases, obj) != module_canvases.end()) {
			// 		if (auto user_data = lv_obj_get_user_data(obj)) {
			// 			args.module_id = *(static_cast<uint32_t *>(user_data));
			// 		}
			// 	}
			// }

			gui_state.force_redraw_patch = false;
		}

		if (gui_state.view_patch_file_changed) {
			gui_state.view_patch_file_changed = false;

			abort_cable(gui_state, notify_queue);
			abort_expander(gui_state, notify_queue);

			// Preserve the currently selected module, so we can restore that after redrawing
			if (auto obj = lv_group_get_focused(group)) {
				if (std::ranges::find(module_canvases, obj) != module_canvases.end()) {
					if (auto user_data = lv_obj_get_user_data(obj)) {
						args.module_id = *(static_cast<uint32_t *>(user_data));
					}
				}
			}

			redraw_patch();
		}

		if (gui_state.back_button.is_just_released()) {
			if (rearrange_confirm.is_visible()) {
				rearrange_confirm.hide();

			} else if (settings_menu.is_visible()) {
				settings_menu.hide();

			} else if (desc_panel.is_visible()) {
				desc_panel.back_event();

			} else if (file_menu.is_visible()) {
				file_menu.back();

			} else if (rearranging) {
				exit_rearrange();

			} else if (gui_state.new_cable) {
				abort_cable(gui_state, notify_queue);

			} else if (gui_state.new_expander) {
				abort_expander(gui_state, notify_queue);

			} else if (highlighted_module_id.has_value() && highlighted_module_obj != nullptr) {
				printf("Focus on play but %p in group %p\n", ui_PlayButton, group);
				lv_group_focus_obj(ui_PlayButton);

			} else {
				page_list.request_new_page_no_history(PageId::MainMenu, args);
				// blur();
			}
		}

		desc_panel.update();
		if (desc_panel.take_rearrange_request())
			request_rearrange({});
		if (desc_panel.did_update_names()) {
			patches.mark_view_patch_modified();
			update_title_bar();
		}

		if (file_menu.did_filesystem_change()) {
			displayed_patch_loc_hash = patches.get_view_patch_loc_hash();
			args.patch_loc_hash = patches.get_view_patch_loc_hash();
			update_title_bar();
		}

		if (is_patch_playloaded)
			redraw_elements();

		if (is_patch_playloaded && !patch_playloader.is_audio_muted()) {
			lv_obj_set_style_border_width(ui_PlayButton, 0, LV_PART_MAIN);

			if (!lv_obj_has_state(ui_PlayButton, LV_STATE_USER_2)) {
				lv_obj_add_state(ui_PlayButton, LV_STATE_USER_2);
			}

		} else if (lv_obj_has_state(ui_PlayButton, LV_STATE_USER_2)) {
			lv_obj_clear_state(ui_PlayButton, LV_STATE_USER_2);
		}

		update_audio_meter(is_patch_playloaded, metaparams, patch_playloader, settings.patch_view, load_meter);

		file_menu.update();

		// Don't poll for patch changes while file menu is open to prevent races on the filesystem.
		if (!file_menu.is_visible())
			poll_patch_file_changed();

		poll_poly_cable_changes();

		hscroll_bar.update();
	}

private:
	void prepare_dynamic_elements() {
		if (dynamic_elements_prepared || displays_suspended)
			return;

		if (patch_playloader.is_loading_patch())
			return;

		if (!is_patch_playloaded)
			return;

		for (auto &canvas : module_canvases) {
			if (!canvas)
				continue;

			auto user_data = lv_obj_get_user_data(canvas);
			if (!user_data)
				continue;

			auto module_idx = *(static_cast<uint32_t *>(user_data));
			if (module_idx >= patch->module_slugs.size())
				continue;

			auto &dyn = dyn_draws.emplace_back(patch_playloader);

			if (!dyn.prepare_module(drawn_elements, module_idx, canvas)) {
				pr_warn("Failed to create dyn draw, removing from PatchView dyn draw vector\n");
				dyn_draws.pop_back();
			}
		}

		dynamic_elements_prepared = true;
	}

	void draw_dynamic_elements() {
		if (dyn_draws.size() == 0)
			return;

		if (patch_playloader.is_loading_patch())
			return;

		if (dyn_draw_throttle && (++dyn_draw_throttle_ctr >= dyn_draw_throttle)) {
			dyn_draw_throttle_ctr = 0;

			dyn_module_idx++;
			if (dyn_module_idx >= dyn_draws.size())
				dyn_module_idx = 0;

			dyn_draws[dyn_module_idx].draw();
		}
	}

	void update_title_bar() {
		lv_label_set_text(ui_PatchName, patch->patch_name.c_str());

		if (settings.patch_view.show_knobset_name) {
			lv_label_set_text(ui_KnobSetName, patch->valid_knob_set_name(active_knobset));
			lv_show(ui_KnobSetName);
		} else {
			lv_hide(ui_KnobSetName);
		}

		update_audio_meter(is_patch_playloaded, metaparams, patch_playloader, settings.patch_view, load_meter);

		if (settings.patch_view.float_loadmeter) {
			lv_obj_set_parent(load_meter, lv_layer_sys());
			// Keep it under everything else on this layer (e.g. Idle Display, blank screensaver)
			lv_obj_move_background(load_meter);
			lv_obj_set_style_bg_opa(load_meter, LV_OPA_80, 0);
			lv_obj_set_x(load_meter, -4);
			lv_obj_set_y(load_meter, 4);
		} else {
			lv_obj_set_parent(load_meter, ui_PatchViewPage);
			lv_obj_move_to_index(load_meter, 2);
			lv_obj_set_style_bg_opa(load_meter, LV_OPA_0, 0);
		}
	}

	void watch_modules() {
		params.text_displays.stop_watching_all();

		if (is_patch_playloaded) {
			for (const auto &drawn_element : drawn_elements) {
				auto &gui_el = drawn_element.gui_element;

				std::visit(overloaded{
							   [](auto const &el) {},
							   [&](DynamicTextDisplay const &el) {
								   params.text_displays.start_watching_display(gui_el.module_idx, gui_el.idx.light_idx);
							   },
						   },
						   drawn_element.element);
			}
		}
	}

	void redraw_elements() {
		// Redraw all elements that have changed state (knobs, lights, etc)
		auto is_visible = [](lv_coord_t pos) {
			auto visible_top = lv_obj_get_scroll_y(ui_PatchViewPage);
			auto visible_bot = visible_top + 240;
			return pos >= visible_top && pos < visible_bot;
		};

		for (auto &drawn_el : drawn_elements) {
			if (!drawn_el.gui_element.obj)
				continue;

			auto module_top_to_obj = lv_obj_get_y(drawn_el.gui_element.obj);
			auto panel_top_to_module_top = lv_obj_get_y(lv_obj_get_parent(drawn_el.gui_element.obj));
			auto panel_top_pos = lv_obj_get_y(ui_ModulesPanel) + lv_obj_get_y(modules_cont);
			auto ypos = module_top_to_obj + panel_top_to_module_top + panel_top_pos;
			auto y2pos = ypos + lv_obj_get_height(drawn_el.gui_element.obj);

			if (!is_visible(ypos) && !is_visible(y2pos))
				continue;

			auto &gui_el = drawn_el.gui_element;

			if (drawn_el.gui_element.count.num_params > 0) {
				auto value =
					patch_playloader.param_value(drawn_el.gui_element.module_idx, drawn_el.gui_element.idx.param_idx);
				auto was_redrawn = redraw_param(drawn_elements, drawn_el, value);

				if (was_redrawn) {
					if (page_settings.map_ring_flash_active)
						map_ring_display.flash_once(gui_el.map_ring, highlighted_module_id == gui_el.module_idx);

					if (page_settings.scroll_to_active_param) {
						lv_obj_scroll_to_view_recursive(gui_el.obj, LV_ANIM_ON);
					}
				}
			}

			if (auto num_light_elements = gui_el.count.num_lights) {
				std::array<float, 3> storage{};
				auto light_vals = std::span{storage.data(), std::min(storage.size(), num_light_elements)};

				for (auto i = 0u; auto &val : light_vals) {
					val = patch_playloader.light_value(gui_el.module_idx, gui_el.idx.light_idx + i);
					i++;
				}

				update_light(drawn_el, light_vals);
			}

			redraw_text_display(drawn_el, gui_el.module_idx, params.text_displays.watch_displays);
		}

		prepare_dynamic_elements();
		draw_dynamic_elements();
	}

	// Redraw everything, keeping the current focus
	void redraw_outdated_elements() {
		auto focused = lv_group_get_focused(group);
		bool is_module_focused = std::ranges::find(module_canvases, focused) != module_canvases.end();

		args.module_id = std::nullopt;
		if (is_module_focused) {
			if (auto user_data = lv_obj_get_user_data(focused))
				args.module_id = *(static_cast<uint32_t *>(user_data));
		}

		// dyn_draws point into the module canvases that redraw_patch() is about to delete
		dyn_draws.clear();
		dynamic_elements_prepared = false;
		redraw_patch();

		if (focused && !is_module_focused)
			lv_group_focus_obj(focused);
	}

	void update_map_ring_style() {
		if (!is_ready) {
			return;
		}

		for (auto &drawn_el : drawn_elements) {
			bool is_on_highlighted_module = (drawn_el.gui_element.module_idx == highlighted_module_id);
			map_ring_display.update(drawn_el, is_on_highlighted_module, is_patch_playloaded);
		}
	}

	void update_cable_style(bool force = false) {
		static MapRingStyle last_cable_style;

		cable_drawer.set_opacity(page_settings.cable_style.opa);

		auto tension_changed = drawn_cable_tension != page_settings.cable_tension;
		drawn_cable_tension = page_settings.cable_tension;
		cable_drawer.set_tension(page_settings.cable_tension);

		if (force || tension_changed || page_settings.cable_style.mode != last_cable_style.mode) {
			if (page_settings.cable_style.mode == MapRingStyle::Mode::ShowAll)
				cable_drawer.draw(*patch);
			else
				cable_drawer.clear();
		}
		last_cable_style = page_settings.cable_style;
	}

	// Re-draw cables when a poly channel count changes after the cables were drawn
	// (e.g. a cable was added/removed, or a module's poly setting was changed)
	void poll_poly_cable_changes() {
		if (page_settings.cable_style.mode != MapRingStyle::Mode::ShowAll)
			return;

		auto now = get_time();
		if (now - last_poly_check_tm < 100)
			return;
		last_poly_check_tm = now;

		if (cable_drawer.channel_counts_changed(*patch))
			cable_drawer.draw(*patch);
	}

	void update_graphic_throttle_setting() {
		if (page_settings.show_graphic_screens) {
			dyn_draw_throttle = std::max(page_settings.graphic_screen_throttle, 1u);
		} else {
			dyn_draw_throttle = 0;
		}
	}

	void redraw_modulename() {
		auto module_id = highlighted_module_id.value_or(0xFFFFFFFF);
		if (module_id >= patch->module_slugs.size())
			return;

		if (highlighted_module_obj == nullptr)
			return;

		lv_show(ui_ModuleName);

		auto module_x = lv_obj_get_x(highlighted_module_obj) + lv_obj_get_x(modules_cont);
		lv_obj_set_x(ui_ModuleName, module_x - lv_obj_get_scroll_left(ui_ModulesPanel));

		auto module_y = lv_obj_get_y(highlighted_module_obj) + lv_obj_get_y(modules_cont);
		auto scroll_y = lv_obj_get_scroll_top(ui_PatchViewPage);
		auto header_y = lv_obj_get_y(ui_ModulesPanel);
		int16_t module_top_on_screen = header_y - scroll_y + module_y;
		int16_t module_bot_on_screen = module_top_on_screen + page_settings.view_height_px;
		int16_t space_above = module_top_on_screen;
		int16_t space_below = 240 - module_bot_on_screen;
		if (space_below > space_above) {
			lv_obj_set_y(ui_ModuleName, module_bot_on_screen - 120 + 16);
		} else {
			lv_obj_set_y(ui_ModuleName, module_top_on_screen - 120 - 9);
		}
	}

	void clear() {
		for (auto &m : module_canvases) {
			if (m)
				lv_obj_del(m);
			m = nullptr;
		}
		highlighted_module_obj = nullptr;
		highlighted_module_id = std::nullopt;
		topleft_module = nullptr;
		initial_selected_module = nullptr;

		module_canvases.clear();
		drawn_elements.clear();
		module_ids.clear();
	}

	void style_module(lv_obj_t *canvas) {
		lv_obj_add_flag(canvas, LV_OBJ_FLAG_SNAPPABLE);

		lv_obj_remove_style(canvas, &Gui::plain_border_style, LV_STATE_DEFAULT);
		lv_obj_remove_style(canvas, &Gui::selected_module_style, LV_STATE_FOCUS_KEY);
		lv_obj_remove_style(canvas, &Gui::rearrange_module_style, LV_STATE_FOCUS_KEY | RearrangingState);
		lv_obj_remove_style(canvas, &Gui::carried_module_style, LV_STATE_EDITED | RearrangingState);

		lv_obj_add_style(canvas, &Gui::plain_border_style, LV_STATE_DEFAULT);
		lv_obj_add_style(canvas, &Gui::selected_module_style, LV_STATE_FOCUS_KEY);
		// While re-arranging, so it's clear which mode we're in. LVGL uses the style whose
		// state selector has the highest value, so these win over the plain focus style,
		// and carried (the group is in edit mode) wins over the other two
		lv_obj_add_style(canvas, &Gui::rearrange_module_style, LV_STATE_FOCUS_KEY | RearrangingState);
		lv_obj_add_style(canvas, &Gui::carried_module_style, LV_STATE_EDITED | RearrangingState);
		lv_obj_add_flag(canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS);
		lv_obj_clear_flag(canvas, LV_OBJ_FLAG_SCROLLABLE);
	}

	///////// Re-arranging modules

	// Stored positions are only used with Compact Layout off, so ask to turn it off first
	void request_rearrange(std::optional<uint16_t> carry_id) {
		if (!page_settings.auto_layout) {
			enter_rearrange(carry_id);
			return;
		}

		rearrange_confirm.show(
			[this, carry_id](unsigned choice) {
				if (choice != 1)
					return;
				// update() sees the layout setting change and re-draws the patch with its stored
				// positions, then starts re-arranging
				page_settings.auto_layout = false;
				gui_state.do_write_settings = true;
				pending_rearrange = carry_id;
			},
			"To re-arrange modules you must turn off Compact Layout. Do that now?",
			"OK");
	}

	void enter_rearrange(std::optional<uint16_t> carry_id) {
		if (!patch || !is_ready || rearranging || page_settings.auto_layout)
			return;

		abort_cable(gui_state, notify_queue);
		abort_expander(gui_state, notify_queue);
		settings_menu.hide();
		file_menu.hide();

		auto px_per_hp = RackSize::px_per_hp(page_settings.view_height_px);
		auto slots = slots_as_arranged(px_per_hp);
		if (slots.empty())
			return;

		auto canvas_width = (int32_t)std::floor(rack_width_px() / px_per_hp);
		auto max_width = (int32_t)std::floor(ModuleLayout::MaxCanvasDim / px_per_hp) - 1;
		auto max_row = (ModuleLayout::MaxCanvasDim - (int32_t)page_settings.view_height_px) / row_pitch_px();

		// Positions are only written to the patch once something actually moves.
		// Until then the modules stay where they're drawn now.
		rearranging.emplace(ModuleRearrange{std::move(slots), canvas_width, max_width, max_row});

		for (auto *canvas : module_canvases)
			lv_obj_add_state(canvas, RearrangingState);

		rebuild_rearrange_group(carry_id);

		if (carry_id && canvas_for(*carry_id)) {
			rearranging->carried = carry_id;
			lv_group_set_editing(group, true);
		}

		notify_queue.put({"Re-arrange: click to pick up/place, push+turn to change rows, Back when done",
						  Notification::Priority::Status,
						  4000});
	}

	void exit_rearrange() {
		std::optional<lv_obj_t *> focused;
		if (auto obj = lv_group_get_focused(group))
			focused = obj;

		rearranging.reset();
		lv_group_set_editing(group, false);

		for (auto *canvas : module_canvases)
			lv_obj_clear_state(canvas, RearrangingState);

		// Back to the normal layout rules, and the normal group with the toolbar buttons
		relayout_rearranged();

		lv_group_remove_all_objs(group);
		is_redrawing = true;
		lv_group_add_obj(group, ui_PlayButton);
		lv_group_add_obj(group, ui_InfoButton);
		lv_group_add_obj(group, ui_KnobButton);
		lv_group_add_obj(group, ui_AddButton);
		lv_group_add_obj(group, ui_SaveButton);
		lv_group_add_obj(group, ui_SettingsButton);
		add_modules_to_group();
		is_redrawing = false;

		if (focused)
			lv_group_focus_obj(*focused);
	}

	// Converts the modules' pixel positions to the HP/row grid.
	// Modules can be a fraction of a pixel narrower than their HP, which adds up along a row,
	// so modules that are flush in pixels are made flush in HP too
	std::vector<ModuleRearrange::Slot> slots_as_arranged(float px_per_hp) const {
		struct Placed {
			lv_obj_t *canvas;
			ModuleLayout::Coord at;
		};
		std::vector<Placed> placed;

		for (auto [i, canvas] : enumerate(module_canvases)) {
			if (i < arranged_positions.size() && arranged_positions[i] && lv_obj_get_user_data(canvas))
				placed.push_back({canvas, *arranged_positions[i]});
		}

		std::ranges::sort(placed, [](Placed const &a, Placed const &b) {
			return a.at.y != b.at.y ? a.at.y < b.at.y : a.at.x < b.at.x;
		});

		std::vector<ModuleRearrange::Slot> slots;
		int32_t row = -1;
		int32_t prev_right_px = 0;
		int32_t prev_right_hp = 0;

		for (auto const &p : placed) {
			auto id = *static_cast<uint32_t *>(lv_obj_get_user_data(p.canvas));
			auto width_px = lv_obj_get_width(p.canvas);
			auto this_row = (int32_t)std::lround((float)p.at.y / row_pitch_px());
			auto width_hp = std::max<int32_t>(1, std::lround(width_px / px_per_hp));

			int32_t x_hp = (this_row != row) ? std::lround(p.at.x / px_per_hp) :
											   prev_right_hp + std::lround((p.at.x - prev_right_px) / px_per_hp);

			slots.push_back({.module_id = (uint16_t)id, .x = x_hp, .row = this_row, .width = width_hp});

			row = this_row;
			prev_right_px = p.at.x + width_px;
			prev_right_hp = x_hp + width_hp;
		}

		return slots;
	}

	void store_rearranged_positions() {
		for (auto const &slot : rearranging->layout.slots()) {
			ModulePosition pos{.module_id = slot.module_id, .x = (int16_t)slot.x, .y = (int16_t)slot.row};

			auto existing = std::ranges::find(patch->module_positions, slot.module_id, &ModulePosition::module_id);
			if (existing != patch->module_positions.end())
				*existing = pos;
			else
				patch->module_positions.push_back(pos);
		}
	}

	// Moves the canvases to match the patch's positions, without re-drawing them
	void relayout_rearranged() {
		arrange_modules();
		fit_rack_container();

		// The cable drawer finds jacks from the canvases' coords, which LVGL only updates
		// in a layout pass. Without this, cables are drawn where the modules were before this move
		lv_obj_update_layout(modules_cont);

		cable_drawer.set_size(lv_obj_get_width(modules_cont) + 12, arranged_height + BottomMarginPx);
		update_cable_style(true);

		if (auto obj = lv_group_get_focused(group); obj && std::ranges::find(module_canvases, obj) != module_canvases.end()) {
			lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
			redraw_modulename();
		}
	}

	// Modules are browsed in the order they appear on screen, and the toolbar is left out
	void rebuild_rearrange_group(std::optional<uint16_t> focus_id) {
		lv_group_remove_all_objs(group);

		add_modules_to_group();

		if (focus_id) {
			if (auto canvas = canvas_for(*focus_id))
				lv_group_focus_obj(canvas);
		}
	}

	lv_obj_t *canvas_for(uint32_t module_id) const {
		for (auto *canvas : module_canvases) {
			if (auto id = static_cast<uint32_t *>(lv_obj_get_user_data(canvas)); id && *id == module_id)
				return canvas;
		}
		return nullptr;
	}

	void rearrange_click(uint16_t module_id) {
		if (std::exchange(suppress_next_click, false))
			return;

		if (rearranging->carried) {
			// Put it down. The group order follows the new layout
			rearranging->carried.reset();
			lv_group_set_editing(group, false);
			rebuild_rearrange_group(module_id);
		} else {
			// Pick it up: in edit mode, turning sends keys to the module rather than moving focus
			rearranging->carried = module_id;
			lv_group_set_editing(group, true);
		}
	}

	void rearrange_step(int dir, bool vertical) {
		if (!rearranging || !rearranging->carried)
			return;

		auto id = *rearranging->carried;
		auto &layout = rearranging->layout;

		if (!(vertical ? layout.step_vert(id, dir) : layout.step_horiz(id, dir)))
			return;

		store_rearranged_positions();
		patches.mark_view_patch_modified();
		// Positions changing doesn't need a full redraw when this page comes back into focus
		patch_revision = patches.get_view_patch_modification_count();

		relayout_rearranged();
	}

	void update_rearrange() {
		// Push+turn changes rows. Always take the motion, so it doesn't build up while browsing
		if (auto motion = metaparams.rotary_pushed.use_motion(); motion != 0) {
			suppress_next_click = true;

			for (auto i = 0; i < std::abs(motion); i++)
				rearrange_step(motion > 0 ? 1 : -1, true);
		}
	}

	static void module_key_cb(lv_event_t *event) {
		auto page = static_cast<PatchViewPage *>(event->user_data);
		if (!page || !page->rearranging || !page->rearranging->carried)
			return;

		auto key = lv_event_get_key(event);
		if (key == LV_KEY_RIGHT)
			page->rearrange_step(1, false);
		else if (key == LV_KEY_LEFT)
			page->rearrange_step(-1, false);
	}

	static void module_click_cb(lv_event_t *event) {
		auto page = static_cast<PatchViewPage *>(event->user_data);
		if (!page)
			return;

		auto obj = event->current_target;
		if (!obj)
			return;
		auto module_id = *(static_cast<uint32_t *>(lv_obj_get_user_data(obj)));

		if (page->rearranging) {
			page->rearrange_click(static_cast<uint16_t>(module_id));
			return;
		}

		// Choosing the module to attach as an expander: finish here instead of opening the module
		if (page->gui_state.new_expander) {
			page->finish_expander(static_cast<uint16_t>(module_id));
			return;
		}

		page->args.module_id = module_id;
		page->args.element_indices = {};
		page->args.detail_mode = false;
		page->page_list.update_state(PageId::PatchView, page->args);
		page->page_list.request_new_page(PageId::ModuleView, page->args);
	}

	// Attach the clicked module to the side chosen in the module view, then go
	// back to that module with the Expanders menu open to show the result.
	void finish_expander(uint16_t target_id) {
		auto beginning = gui_state.new_expander.value();

		if (auto err = expander_target_error(*patch, beginning, target_id)) {
			notify_queue.put({err, Notification::Priority::Error, 2000});
			return;
		}

		auto conn = ExpanderConnection::make(beginning.module_id, beginning.side, target_id);
		patch->add_expander(conn);
		patches.mark_view_patch_modified();

		if (is_patch_playloaded)
			patch_mod_queue.put(AddExpander{.conn = conn});

		gui_state.new_expander = std::nullopt;
		gui_state.reopen_expander_menu = true;

		auto msg = "Attached " + module_display_name(*patch, target_id) + " to the " +
				   std::string{expander_side_name(beginning.side)} + " side of " +
				   module_display_name(*patch, beginning.module_id);
		notify_queue.put({msg, Notification::Priority::Status, 2000});

		args.module_id = beginning.module_id;
		args.element_indices = {};
		args.detail_mode = false;
		page_list.update_state(PageId::PatchView, args);
		page_list.request_new_page(PageId::ModuleView, args);
	}

	static void module_focus_cb(lv_event_t *event) {
		auto page = static_cast<PatchViewPage *>(event->user_data);
		if (!page)
			return;

		auto this_module_obj = lv_group_get_focused(page->group);
		if (!this_module_obj)
			return;

		auto user_data = lv_obj_get_user_data(this_module_obj);
		if (!user_data) {
			return;
		}

		uint32_t module_id = *(static_cast<uint32_t *>(user_data));
		if (module_id >= page->patch->module_slugs.size())
			return;

		page->highlighted_module_id = module_id;
		page->highlighted_module_obj = this_module_obj;

		// move currently focussed module to the front z-index so its outline displays
		lv_obj_move_foreground(this_module_obj);
		page->cable_drawer.move_foreground();

		const auto this_slug = page->patch->module_slugs[module_id];
		auto alias = page->patch->get_module_alias(static_cast<uint16_t>(module_id));
		if (!alias.empty()) {
			lv_label_set_text(ui_ModuleName, alias.data());
		} else if (auto display_name = ModuleFactory::getModuleDisplayName(this_slug); display_name.length()) {
			lv_label_set_text(ui_ModuleName, display_name.data());
		} else {
			lv_label_set_text(ui_ModuleName, "");
		}

		page->redraw_modulename();

		page->update_map_ring_style();
	}

	static void scroll_end_cb(lv_event_t *event) {
		auto page = static_cast<PatchViewPage *>(event->user_data);
		page->redraw_modulename();
		page->hscroll_bar.show();
	}

	static void playbut_cb(lv_event_t *event) {
		auto page = static_cast<PatchViewPage *>(event->user_data);

		if (!page->is_patch_playloaded) {
			// Don't try to load missing plugins if we play the patch for the first time.
			// Because in order to get here, the user just opened the patch and would have been asked a moment ago.
			// page->missing_plugins.start(page->patches.get_view_patch(), page->group, [page = page](bool did_load) {
			page->patch_playloader.request_load_view_patch();
			// });

		} else if (page->patch_playloader.is_audio_muted()) {
			page->missing_plugins.start(page->patches.get_playing_patch(), page->group, [page = page](bool did_load) {
				if (did_load) {
					page->patch_playloader.request_reload_playing_patch(true);
					page->gui_state.force_redraw_patch = true;
				} else {
					page->patch_playloader.apply_suggested_audio_settings();
					page->patch_playloader.resume_audio();
				}
			});

		} else {
			page->patch_playloader.stop_audio();
		}
	}

	static void button_focussed_cb(lv_event_t *event) {
		auto page = static_cast<PatchViewPage *>(event->user_data);
		if (!page)
			return;
		lv_label_set_text(ui_ModuleName, "");
		lv_hide(ui_ModuleName);
		lv_obj_scroll_to_y(page->base, 0, LV_ANIM_ON);
		page->highlighted_module_id = std::nullopt;
		page->update_map_ring_style();

		if (!page->is_redrawing) {
			page->settings_menu.hide();
			page->file_menu.hide();
		}

		if (event->target == ui_SaveButton) {
			lv_label_set_text(ui_PatchName, page->patches.get_view_patch_filename().c_str());
		} else {
			page->update_title_bar();
		}
	}

	static void add_module_cb(lv_event_t *event) {
		auto page = static_cast<PatchViewPage *>(event->user_data);
		if (!page)
			return;
		abort_cable(page->gui_state, page->notify_queue);
		abort_expander(page->gui_state, page->notify_queue);
		page->load_page(PageId::ModuleList, page->args);
	}

	static void knob_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<PatchViewPage *>(event->user_data);

		abort_cable(page->gui_state, page->notify_queue);
		abort_expander(page->gui_state, page->notify_queue);
		page->load_page(PageId::KnobSetView,
						{.patch_loc_hash = page->args.patch_loc_hash, .view_knobset_id = page->active_knobset});
	}

	static void desc_open_cb(lv_event_t *event) {
		auto page = static_cast<PatchViewPage *>(event->user_data);
		abort_cable(page->gui_state, page->notify_queue);
		abort_expander(page->gui_state, page->notify_queue);
		page->show_desc_panel();
	}

	void show_desc_panel() {
		desc_panel.set_patch(patch);
		desc_panel.set_filename(patches.get_view_patch_filename());
		desc_panel.show();
	}

private:
	lv_obj_t *base;
	lv_obj_t *modules_cont;
	CableDrawer<DefaultBufferWidth, MaxBufferHeight> cable_drawer;

	ModuleDisplaySettings &page_settings;
	PatchViewSettingsMenu settings_menu;

	unsigned active_knobset = 0;

	PatchDescriptionPanel desc_panel;

	PatchViewFileMenu file_menu;

	MapRingDisplay map_ring_display;

	std::optional<uint32_t> highlighted_module_id{};
	lv_obj_t *highlighted_module_obj = nullptr;

	PatchData *patch = patches.get_view_patch();

	std::vector<lv_obj_t *> module_canvases;
	std::vector<uint32_t> module_ids;
	std::vector<DrawnElement> drawn_elements;
	unsigned drawn_elements_revision = 0;
	bool is_patch_playloaded = false; //loaded into the player: might be paused or playing
	bool is_ready = false;

	PatchLocHash displayed_patch_loc_hash;
	RackLayout drawn_rack_layout{};

	// Where the next module goes, while draw_modules() is laying them out
	static constexpr lv_coord_t RowGapPx = 3;
	static constexpr lv_coord_t BottomMarginPx = 30;

	// Top-left-most module as arranged, so the view can open on it
	lv_obj_t *topleft_module = nullptr;
	lv_obj_t *initial_selected_module = nullptr;

	// Extent of the modules as arranged, filled in by arrange_modules()
	lv_coord_t arranged_width = RackSize::ViewWidthPx;
	lv_coord_t arranged_height = 0;
	// Where arrange_modules() put each of module_canvases (nullopt if it didn't fit)
	std::vector<std::optional<ModuleLayout::Coord>> arranged_positions;

	struct Rearranging {
		ModuleRearrange layout;
		std::optional<uint16_t> carried{};
	};
	std::optional<Rearranging> rearranging;
	// Set on every module canvas while re-arranging, to change its focus outline
	static constexpr lv_state_t RearrangingState = LV_STATE_USER_1;
	// Waiting for the patch to be re-drawn without Compact Layout (holds the module to pick up, if any)
	std::optional<std::optional<uint16_t>> pending_rearrange;
	ConfirmPopup rearrange_confirm;
	// The release at the end of a push+turn still reaches LVGL as a click
	bool suppress_next_click = false;
	uint8_t drawn_cable_tension = ModuleDisplaySettings::DefaultCableTension;
	bool is_redrawing = false;
	uint32_t patch_revision = 0xFFFFFFFF;
	uint32_t patch_file_timestamp = 0;
	uint64_t last_poly_check_tm = 0;

	struct focussed_context {
		PatchViewPage *page;
		uint32_t selected_module_id;
	};

	std::vector<DynamicDisplay> dyn_draws;
	unsigned dyn_draw_throttle_ctr = 1;
	unsigned dyn_draw_throttle = 2;
	unsigned dyn_module_idx = 0;
	bool dynamic_elements_prepared = false;

	lv_obj_t *load_meter;

	HScrollBar hscroll_bar{ui_PatchViewPage, ui_ModulesPanel};
};

} // namespace MetaModule
