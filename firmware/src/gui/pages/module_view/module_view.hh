#pragma once
#include "gui/dyn_display.hh"
#include "gui/elements/map_ring_animate.hh"
#include "gui/helpers/load_meter.hh"
#include "gui/helpers/roller_hover_text.hh"
#include "gui/module_menu/plugin_module_menu.hh"
#include "gui/pages/base.hh"
#include "gui/pages/cable_drawer.hh"
#include "gui/pages/make_cable.hh"
#include "gui/pages/make_expander.hh"
#include "gui/pages/module_view/action_menu.hh"
#include "gui/pages/module_view/element_layout.hh"
#include "gui/pages/module_view/mapping_pane.hh"
#include "gui/pages/module_view/settings_menu.hh"
#include "gui/pages/page_list.hh"

extern "C" {
LV_FONT_DECLARE(ui_font_Star16);
}

namespace MetaModule
{

struct ModuleViewPage : PageBase {

	ModuleViewPage(PatchContext context)
		: PageBase{context, PageId::ModuleView}
		, cable_drawer{ui_ModuleImage, drawn_elements}
		, map_ring_display{settings.module_view}
		, page_settings{settings.module_view}
		, settings_menu{settings.module_view, gui_state}
		, patch{patches.get_view_patch()}
		, mapping_pane{patches,
					   module_mods,
					   params,
					   metaparams,
					   args,
					   page_list,
					   notify_queue,
					   gui_state,
					   patch_playloader}
		, action_menu{module_mods, patches, page_list, patch_playloader, notify_queue, context.ramdisk, gui_state}
		, roller_hover(ui_ElementRollerPanel, ui_ElementRoller)
		, module_context_menu{patch_playloader}
		, dyn_draw{patch_playloader} {

		init_bg(ui_MappingMenu);

		// Only ask the player about poly channels when the viewed patch is the playing patch
		cable_drawer.set_channel_lookup([this](Jack out, Jack in) -> unsigned {
			return is_patch_playloaded ? patch_playloader.num_poly_cable_channels(out, in) : 0;
		});

		lv_draw_img_dsc_init(&img_dsc);

		lv_obj_remove_style(ui_ElementRoller, nullptr, LV_STATE_EDITED);
		lv_obj_remove_style(ui_ElementRoller, nullptr, LV_STATE_FOCUS_KEY);

		lv_obj_add_flag(ui_MappingParameters, LV_OBJ_FLAG_HIDDEN);

		element_highlights.clear();

		auto roller_label = lv_obj_get_child(ui_ElementRoller, 0);
		lv_label_set_recolor(roller_label, true);

		// The roller font has no star, which marks the Idle Display: fall back to a font that does
		roller_font = ui_font_MuseoSansRounded70016;
		roller_font.fallback = &ui_font_Star16;
		lv_obj_set_style_text_font(ui_ElementRoller, &roller_font, LV_PART_MAIN);
		lv_obj_set_style_text_font(ui_ElementRoller, &roller_font, LV_PART_SELECTED);
		roller_hover.set_font(&roller_font);

		lv_hide(ui_ModuleViewCableCancelBut);

		lv_group_remove_all_objs(group);
		lv_group_add_obj(group, ui_ModuleViewHideBut);
		lv_group_add_obj(group, ui_ModuleViewActionBut);
		lv_group_add_obj(group, ui_ModuleViewSettingsBut);
		lv_group_add_obj(group, ui_ModuleViewCableCancelBut);
		lv_group_add_obj(group, ui_ElementRoller);
		lv_group_focus_obj(ui_ElementRoller);

		lv_group_add_obj(group, ui_ModuleViewExtraMenuRoller);
		lv_hide(ui_ModuleViewExtraMenuRoller);

		lv_group_set_wrap(group, settings.module_view.nav_wrapping);

		lv_obj_add_event_cb(ui_ElementRoller, roller_scrolled_cb, LV_EVENT_KEY, this);
		lv_obj_add_event_cb(ui_ElementRoller, roller_click_cb, LV_EVENT_SHORT_CLICKED, this);
		lv_obj_add_event_cb(ui_ElementRoller, roller_focus_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_ElementRoller, roller_pressed_cb, LV_EVENT_PRESSED, this);
		lv_obj_add_event_cb(ui_ModuleViewCableCancelBut, cancel_cable_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_ModuleViewHideBut, fullscreen_but_cb, LV_EVENT_CLICKED, this);

		lv_obj_add_event_cb(ui_ModuleViewHideBut, jump_to_roller_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_ModuleViewActionBut, jump_to_roller_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_ModuleViewSettingsBut, jump_to_roller_cb, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_ModuleViewCableCancelBut, jump_to_roller_cb, LV_EVENT_FOCUSED, this);

		load_meter = create_load_meter(lv_layer_sys());
		lv_obj_set_align(load_meter, LV_ALIGN_TOP_LEFT);
		lv_obj_set_y(load_meter, -2);
		lv_hide(load_meter);

		// lv_obj_set_x(roller_hover.get_cont(), 8);
		lv_obj_set_style_pad_left(lv_obj_get_child(roller_hover.get_cont(), 0), 15, 0);
		lv_obj_set_style_pad_right(lv_obj_get_child(roller_hover.get_cont(), 0), 10, 0);
	}

	void prepare_focus() override {
		lv_disable_long_press();

		roller_hover.hide();

		patch = patches.get_view_patch();

		is_patch_playloaded = patch_is_playing(args.patch_loc_hash);

		this_module_id = args.module_id.value_or(this_module_id);

		if (args.patch_loc_hash) {
			file_change_poll.force_next_poll();
			poll_patch_file_changed();
		}

		if (!read_slug()) {
			page_list.request_new_page(PageId::PatchView, args);
			pr_err("Module id out of range, or patch is invalid\n");
			return;
		}

		moduleinfo = ModuleFactory::getModuleInfo(slug);
		if (moduleinfo.width_hp == 0) {
			page_list.request_new_page(PageId::PatchView, args);
			pr_err("Module hp is 0, cannot draw module\n");
			return;
		}

		lv_label_set_text(ui_ElementRollerModuleName, module_display_name(*patch, this_module_id).c_str());
		lv_label_set_recolor(ui_ElementRollerModuleName, true);

		has_context_menu = module_context_menu.create_options_menu(slug, this_module_id);

		current_group.reset();
		open_group_for_target = true;
		full_screen_mode = false;

		redraw_module();

		lv_hide(ui_ModuleViewActionMenu);
		lv_hide(ui_AutoMapSelectPanel);
		lv_hide(ui_MIDIMapPanel);

		update_button_bar();

		if (!gui_state.new_cable && !gui_state.new_expander) {
			settings_menu.prepare_focus(group);
			action_menu.prepare_focus(group, this_module_id, is_patch_playloaded);

			// Coming back from attaching an expander: show the result
			if (gui_state.reopen_expander_menu) {
				gui_state.reopen_expander_menu = false;
				show_expanders_on_update = true;
			}
		}

		quick_control_mode = false;
		suppress_next_click = false;

		if (settings.module_view.float_loadmeter) {
			update_audio_meter(is_patch_playloaded, metaparams, patch_playloader, settings.module_view, load_meter);
		} else {
			lv_hide(load_meter);
		}
	}

	void update() override {
		if (show_expanders_on_update) {
			show_expanders_on_update = false;
			action_menu.show_expanders();
		}

		// Back button
		if (gui_state.back_button.is_just_released()) {

			if (action_menu.is_visible() || action_menu.keyboard_visible()) {
				action_menu.back();

			} else if (settings_menu.is_visible()) {
				settings_menu.hide();

			} else if (metaparams.rotary_button.is_pressed() && mode == ViewMode::List) {
				handle_encoder_back_removal();

			} else if (mode == ViewMode::Mapping) {
				mapping_pane.back_event();

			} else if (mode == ViewMode::ModuleContextMenu) {
				module_context_menu.back_event();

			} else if (mapping_pane.control_popup_visible()) {
				mapping_pane.hide_control_popup();

			} else if (full_screen_mode) {
				exit_fullscreen();

			} else if (mode == ViewMode::List && current_group) {
				// Inside an element group: back returns to the top-level list
				exit_group();

			} else if (mode == ViewMode::List && choosing_display) {
				exit_choose_display();

			} else if (mode == ViewMode::List) {
				args.module_id = this_module_id;
				load_prev_page();
			}
		}

		// File Browser
		if (gui_state.file_browser_visible.just_went_low()) {
			// File Browser detected as just closed
			if (mode == ViewMode::ModuleContextMenu) {
				show_roller();
			}
		}

		mapping_pane.update_control_popup();

		// Mapping pane
		if (mode == ViewMode::Mapping) {
			mapping_pane.update();
			if (mapping_pane.wants_to_close()) {
				if (mapping_pane.modified_elements())
					populate_roller();
				else
					show_roller();
			}

			// Right-click menu
		} else if (mode == ViewMode::ModuleContextMenu) {
			module_context_menu.update();
			if (module_context_menu.wants_to_close()) {
				show_roller();
			}
		}

		// Action menu
		if (action_menu.is_visible()) {
			action_menu.update();
		}

		if (action_menu.take_choose_display_request()) {
			enter_choose_display();
		}

		// Refresh the list once the menu is closed, so it doesn't take focus from the menu
		if (!action_menu.is_visible() && action_menu.take_idle_display_changed()) {
			populate_roller();
		}

		// Knobset changed
		if (is_patch_playloaded && active_knobset != page_list.get_active_knobset()) {
			args.view_knobset_id = page_list.get_active_knobset();
			active_knobset = page_list.get_active_knobset();
			redraw_module();

			if (mode == ViewMode::Mapping)
				mapping_pane.refresh();
		}

		// Settings changed
		if (settings_menu.take_display_changed()) {
			update_map_ring_style();
			update_cable_style();
			update_graphic_throttle_setting();
			populate_roller();
		}

		// Patch file changed via wifi/disk
		poll_patch_file_changed();

		poll_poly_cable_changes();

		if (gui_state.force_redraw_patch || gui_state.view_patch_file_changed) {

			abort_cable(gui_state, notify_queue);
			abort_expander(gui_state, notify_queue);

			// Check if module slug changed: go to patch view if it did
			// Otherwise re-draw the patch
			auto prev_slug = slug;
			patch = patches.get_view_patch();
			auto ok = read_slug();
			if (!ok || prev_slug != slug) {
				// A different module is at this module_id now: its stacking order does not apply
				stack_order_module_id.reset();
				page_list.request_new_page(PageId::PatchView, args);
			} else {
				if (gui_state.force_redraw_patch)
					blur();
				prepare_focus();
			}

			gui_state.force_redraw_patch = false;
			gui_state.view_patch_file_changed = false;
		}

		// Handle patch modification requests
		bool patch_modified = handle_patch_mods();

		// Redraw if the patch was modified, or if loading a patch re-populated modules' elements
		if (patch_modified || drawn_elements_revision != ModuleFactory::getElementsRevision()) {
			redraw_module();
			mapping_pane.refresh();

			// Redrawing hands input back to this page: return it to the action
			// menu, or to the popup it has open (e.g. the Expanders list)
			if (action_menu.is_visible()) {
				if (!action_menu.popup_visible())
					focus_button_bar();
				action_menu.reactivate_group();
			}
		}

		// Draw the on-screen elements (knobs, lights, etc)
		if (is_patch_playloaded) {
			redraw_elements();
		}

		// Hover text
		roller_hover.update();

		// Hide the hover text if we are on one of the action buttons
		if (lv_group_get_focused(group) == ui_ModuleViewActionBut ||
			lv_group_get_focused(group) == ui_ModuleViewSettingsBut ||
			lv_group_get_focused(group) == ui_ModuleViewCableCancelBut ||
			lv_group_get_focused(group) == ui_ModuleViewHideBut)
		{
			roller_hover.hide();
		}

		if (mode == ViewMode::List && !action_menu.is_visible() && !settings_menu.is_visible()) {
			handle_quick_assign();
		}

		if (settings.module_view.float_loadmeter) {
			update_audio_meter(is_patch_playloaded, metaparams, patch_playloader, settings.module_view, load_meter);
		} else {
			lv_hide(load_meter);
		}

		auto ht = lv_obj_get_height(ui_ElementRollerButtonCont);
		lv_obj_set_height(ui_ElementRoller, 240 - ht);
	}

	bool handle_patch_mods() {
		bool refresh = false;

		while (auto patch_mod = module_mods.get()) {
			patches.mark_view_patch_modified();

			// Apply to this thread's copy of patch
			std::visit(overloaded{
						   [&, this](AddMapping &mod) { refresh = patch->add_update_mapped_knob(mod.set_id, mod.map); },
						   [&, this](AddMidiMap &mod) { refresh = patch->add_update_midi_map(mod.map); },
						   [&, this](AddInternalCable &mod) {
							   refresh = true;
							   patch->add_internal_cable(mod.in, mod.out);
						   },
						   [&, this](AddJackMapping &mod) {
							   mod.type == ElementType::Output ?
								   patch->add_mapped_outjack(mod.panel_jack_id, mod.jack) :
								   patch->add_mapped_injack(mod.panel_jack_id, mod.jack);
							   refresh = true;
						   },
						   [&, this](DisconnectJack &mod) {
							   mod.type == ElementType::Output ? patch->disconnect_outjack(mod.jack) :
																 patch->disconnect_injack(mod.jack);
							   refresh = true;
						   },
						   [&, this](RemoveJackMappings &mod) {
							   mod.type == ElementType::Output ? patch->remove_outjack_mappings(mod.jack) :
																 patch->remove_injack_mappings(mod.jack);
							   refresh = true;
						   },
						   [&, this](RemoveInternalCable &mod) {
							   patch->remove_internal_cable(mod.out, mod.in);
							   refresh = true;
						   },
						   [&, this](RemoveJackMapping &mod) {
							   mod.type == ElementType::Output ?
								   patch->remove_mapped_outjack(mod.panel_jack_id, mod.jack) :
								   patch->remove_mapped_injack(mod.panel_jack_id, mod.jack);
							   refresh = true;
						   },
						   [&, this](RemoveMapping &mod) {
							   patch->remove_mapping(mod.set_id, mod.map);
							   refresh = true;
						   },
						   [&, this](RemoveEmptyKnobSet &mod) {
							   remove_empty_view_knobset(mod.set_id);
							   refresh = true;
						   },
						   [&, this](SetModuleBypass &mod) {
							   patch->set_module_bypassed(mod.module_id, mod.bypassed);
							   refresh = true;
						   },
						   [&, this](AddExpander &mod) { refresh = patch->add_expander(mod.conn); },
						   [&, this](RemoveExpander &mod) {
							   patch->remove_expander(mod.conn);
							   refresh = true;
						   },
						   [&](auto &m) { refresh = false; },
					   },
					   patch_mod.value());

			// Forward the mod to the audio/patch_player queue
			if (is_patch_playloaded)
				patch_mod_queue.put(patch_mod.value());
		}

		return refresh;
	}

	void release_displays() final {
		dyn_draw.blur();
		dynamic_elements_prepared = false;
	}

	void blur() final {
		mapping_pane.reset_disconnect_mode();
		module_context_menu.blur();
		dyn_draw.blur();
		params.text_displays.stop_watching_all();
		params.param_value_string.stop_watching();
		settings_menu.hide();
		action_menu.hide();
		lv_hide(load_meter);
		lv_enable_long_press();
		last_button_focused = nullptr;
		choosing_display = false;
	}

private:
	void reset_module_page() {
		for (auto &b : element_highlights)
			lv_obj_del(b);
		element_highlights.clear();

		dyn_draw.blur();

		// This should delete all canvas children
		// which includes drawn_elements and dyn canvases
		if (canvas)
			lv_obj_del(canvas);

		drawn_elements.clear();

		opts.clear();
		roller_drawn_el_idx.clear();
		cur_selected = std::numeric_limits<decltype(cur_selected)>().max(); // No row selected
	}

	bool read_slug() {
		if (!args.module_id)
			return false;
		auto module_id = args.module_id.value();

		if (module_id >= patch->module_slugs.size())
			return false;

		slug = patch->module_slugs[module_id];
		return true;
	}

	void show_context_menu() {
		if (!full_screen_mode) {
			mode = ViewMode::ModuleContextMenu;
			lv_hide(ui_ElementRoller);
			roller_hover.hide();
			module_context_menu.show();
		}
	}

	static void cancel_cable_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewPage *>(event->user_data);

		if (page->choosing_display) {
			page->exit_choose_display();
			return;
		}

		abort_cable(page->gui_state, page->notify_queue);
		abort_expander(page->gui_state, page->notify_queue);
		page->page_list.request_new_page(PageId::PatchView, page->args);
	}

	// While patching a cable, attaching an expander, or choosing a display, the
	// button bar only has a Cancel button and a label saying what we're doing
	void update_button_bar() {
		if (gui_state.new_cable || gui_state.new_expander || choosing_display) {
			lv_hide(ui_ModuleViewHideBut);
			lv_hide(ui_ModuleViewActionBut);
			lv_hide(ui_ModuleViewSettingsBut);
			lv_show(ui_ModuleViewCableCancelBut);
			lv_show(ui_ModuleViewCableCreateLabel);
			lv_label_set_text(ui_ModuleViewCableCreateLabel,
							  gui_state.new_cable	 ? "Creating a cable" :
							  gui_state.new_expander ? "Attaching an expander" :
													   "Choosing Idle Display");
			lv_label_set_text(ui_ModuleViewCabelCancelLabel, choosing_display ? "Cancel" : "Cancel Cable");
			lv_obj_set_style_pad_bottom(ui_ElementRollerButtonCont, 8, LV_PART_MAIN);
			lv_obj_set_style_pad_row(ui_ElementRollerButtonCont, 8, LV_PART_MAIN);
			lv_obj_set_flex_align(
				ui_ElementRollerButtonCont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
		} else {
			lv_show(ui_ModuleViewHideBut);
			lv_show(ui_ModuleViewActionBut);
			lv_show(ui_ModuleViewSettingsBut);
			lv_hide(ui_ModuleViewCableCancelBut);
			lv_hide(ui_ModuleViewCableCreateLabel);
			lv_obj_set_style_pad_bottom(ui_ElementRollerButtonCont, 2, LV_PART_MAIN);
			lv_obj_set_style_pad_row(ui_ElementRollerButtonCont, -4, LV_PART_MAIN);
			lv_obj_set_flex_align(
				ui_ElementRollerButtonCont, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
		}

		// Resize the roller now, so the roller and its hover text are positioned for the new bar
		lv_obj_update_layout(ui_ElementRollerButtonCont);
		lv_obj_set_height(ui_ElementRoller, 240 - lv_obj_get_height(ui_ElementRollerButtonCont));
		roller_hover.hide();
	}

	static void fullscreen_but_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewPage *>(event->user_data);

		page->enter_fullscreen();
		lv_obj_scroll_to_x(ui_ModuleImage, 0, LV_ANIM_ON);

		page->cur_selected = page->first_selectable_row();
		lv_group_focus_obj(ui_ElementRoller);
		lv_roller_set_selected(ui_ElementRoller, page->cur_selected, LV_ANIM_OFF);
		lv_event_send(ui_ElementRoller, LV_EVENT_SCROLL, nullptr);
	}

	// Defined in module_view/element_roller.cc:
	void show_roller();
	void populate_roller();
	void populate_element_objects();
	void add_element_highlight(DrawnElement const &drawn_element);
	void unhighlight_component(uint32_t prev_sel);
	void unhighlight_element(size_t idx);
	void highlight_row(uint32_t roller_idx);
	void highlight_component(size_t idx, bool scroll_into_view = true);
	void focus_button_bar(bool first_button = false);
	void click_cable_destination(unsigned drawn_idx);
	void click_altparam_action(DrawnElement const &drawn_element);
	void manual_control_popup(DrawnElement const &drawn_element);
	void send_param_value(float value, GuiElement const &gui_element);
	void click_graphic_display(DrawnElement const &drawn_element, DynamicGraphicDisplay const *el);
	void click_normal_element(DrawnElement const &drawn_element);
	static void roller_scrolled_cb(lv_event_t *event);
	static void roller_click_cb(lv_event_t *event);
	static void roller_focus_cb(lv_event_t *event);
	static void roller_pressed_cb(lv_event_t *event);
	static void jump_to_roller_cb(lv_event_t *event);
	std::optional<unsigned> get_drawn_idx(unsigned roller_idx);
	std::optional<unsigned> get_group_idx(unsigned roller_idx) const;
	bool is_listable(unsigned drawn_idx) const;
	bool is_listed(unsigned drawn_idx) const;
	unsigned first_selectable_row() const;
	unsigned default_row() const;

	// Element grouping and ordering (defined in module_view/element_roller.cc)
	void build_element_layout();
	std::optional<unsigned> find_drawn_idx(ElementCount::Indices indices) const;
	void enter_group(unsigned group_idx);
	void exit_group();

	// Defined in module_view/draw_module.cc
	void prepare_dynamic_elements();
	static constexpr unsigned FullHeightPx = 240;
	static constexpr unsigned ScreenWidthPx = 320;

	unsigned resize_module_image(unsigned max);
	void redraw_module();
	unsigned module_draw_height();

	// Center vertically in case module is scaled to fit to screen width
	lv_coord_t module_y_offset() const {
		return (lv_coord_t)(FullHeightPx - module_height) / 2;
	}

	void enter_fullscreen();
	void exit_fullscreen();
	void save_element_stacking_order();
	void restore_element_stacking_order();
	void watch_element(DrawnElement const &drawn_element);
	void redraw_elements();
	void update_map_ring_style();
	void update_cable_style(bool force = false);
	void poll_poly_cable_changes();
	void update_graphic_throttle_setting();

	// Defined in module_view/idle_display.cc
	bool is_idle_display(DrawnElement const &drawn_element) const;
	void select_display(DrawnElement const &drawn_element);
	void deselect_display();
	void enter_choose_display();
	void exit_choose_display();
	void change_roller_listing();

	// Defined in module_view/quick_assign.cc
	void handle_quick_assign();
	void handle_encoder_back_removal();
	const DrawnElement *get_highlighted_element();
	void remove_nonmidi_mappings(uint16_t module_id, uint16_t param_id);
	// Returns true if any mappings were found
	bool remove_mappings(uint16_t module_id, uint16_t param_id, unsigned target_knobset);
	void perform_knob_assign(uint16_t knob_id, const DrawnElement *element);
	void perform_midi_assign(uint16_t midi_id, const DrawnElement *element);
	void perform_jack_assign(const DrawnElement *element, ElementType jack_type);
	bool cycle_port_selection(const DrawnElement *element, int motion, ElementType jack_type);

	CableDrawer<320, 240> cable_drawer;

	ModuleInfoView moduleinfo;
	PatchModQueue module_mods;

	MapRingDisplay map_ring_display;

	ModuleDisplaySettings &page_settings;
	ModuleViewSettingsMenu settings_menu;

	std::string opts;
	uint16_t this_module_id = 0;
	uint32_t cur_selected = 0;
	std::string_view slug = "";
	bool is_patch_playloaded = false;
	PatchData *patch;

	unsigned active_knobset = 0;

	std::vector<lv_obj_t *> element_highlights;
	std::vector<DrawnElement> drawn_elements;
	unsigned drawn_elements_revision = 0;

	// Drawn element indices, ordered back to front: used to keep the stacking order of
	// overlapping controls (e.g. concentric knobs) when the module is re-drawn
	std::vector<uint16_t> element_stack_order;
	std::optional<uint16_t> stack_order_module_id;

	std::vector<int> roller_drawn_el_idx;

	// Element grouping, ordering, and custom names
	ElementLayout layout;
	std::optional<unsigned> current_group{};

	// Set when the page is (re)entered: the element we were sent to opens its
	// group. Without this, any later re-populate (a settings change, say)
	// would re-open a group the user had just backed out of.
	bool open_group_for_target = false;

	lv_obj_t *canvas = nullptr;
	ModuleViewMappingPane mapping_pane;

	ModuleViewActionMenu action_menu;

	lv_color_t buffer[LV_CANVAS_BUF_SIZE_TRUE_COLOR_ALPHA(240, 240)]{};
	lv_draw_img_dsc_t img_dsc{};

	// The roller's font, with a fallback for the star
	lv_font_t roller_font{};

	enum class ViewMode { List, Mapping, ModuleContextMenu } mode{ViewMode::List};

	RollerHoverText roller_hover;

	PluginModuleMenu module_context_menu;
	bool has_context_menu = false;

	DynamicDisplay dyn_draw;
	bool dynamic_elements_prepared = false;
	unsigned dyn_draw_throttle_ctr = 0;
	unsigned dyn_draw_throttle = 16;

	bool full_screen_mode = false;

	// Height the module is currently rasterized at
	unsigned module_height = FullHeightPx;
	bool show_expanders_on_update = false;

	std::optional<GuiElement> pending_action_param_clear{};

	enum { RollerHeaderTag = -1, ContextMenuTag = -2, BackTag = -3 };

	// Roller rows that open a group are tagged GroupTagBase - group_idx
	static constexpr int GroupTagBase = -100;
	static constexpr int group_row_tag(unsigned group_idx) {
		return GroupTagBase - (int)group_idx;
	}
	static constexpr bool is_group_tag(int tag) {
		return tag <= GroupTagBase;
	}
	static constexpr unsigned group_from_tag(int tag) {
		return (unsigned)(GroupTagBase - tag);
	}

	uint16_t selected_input_port = 0;
	uint16_t selected_output_port = 0;

	bool suppress_next_click = false;

	// Listing only this module's displays, to pick one as the patch's Idle Display
	bool choosing_display = false;
	bool quick_control_mode = false;
	bool display_toggled_this_press = false;
	Toggler quickmap_rotary_button;

	uint64_t last_poly_check_tm = 0;

	lv_obj_t *load_meter;
	lv_obj_t *last_button_focused = nullptr;
};

} // namespace MetaModule
