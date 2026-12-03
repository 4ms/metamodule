#pragma once
#include "CoreModules/elements/elements_index.hh"
#include "gui/ui_scale.h"
#include "gui/elements/context.hh"
#include "gui/elements/element_name.hh"
#include "gui/gui_state.hh"
#include "gui/helpers/lv_helpers.hh"
#include "gui/notify/queue.hh"
#include "gui/pages/add_map_popup.hh"
#include "gui/pages/choice_popup.hh"
#include "gui/pages/confirm_popup.hh"
#include "gui/pages/helpers.hh"
#include "gui/pages/keyboard_entry.hh"
#include "gui/pages/manual_control_popup.hh"
#include "gui/pages/midi_map_input.hh"
#include "gui/pages/module_view/mapping_pane_list.hh"
#include "gui/pages/page_list.hh"
#include "gui/slsexport/meta5/ui.h"
#include "metaparams.hh"
#include "params/expanders.hh"
#include "params/params_state.hh"

namespace MetaModule
{

//TODO: Separate this into CableMappingPane, ParamMappingPane
struct ModuleViewMappingPane {
	ModuleViewMappingPane(OpenPatchManager &patches,
						  PatchModQueue &patch_mod_queue,
						  ParamsMidiState &params,
						  MetaParams &metaparams,
						  PageArguments &args,
						  PageList &page_list,
						  NotificationQueue &notify_queue,
						  GuiState &gui_state,
						  PatchPlayLoader &playloader)
		: pane_group(lv_group_create())
		, patch{patches.get_view_patch()}
		, params{params}
		, metaparams{metaparams}
		, args{args}
		, page_list{page_list}
		, notify_queue{notify_queue}
		, gui_state{gui_state}
		, add_map_popup{patch_mod_queue, metaparams}
		, control_popup{patches, patch_mod_queue, playloader, params.param_value_string}
		, midi_map_popup{params, metaparams}
		, patch_mod_queue{patch_mod_queue}
		, patches{patches} {

		lv_obj_add_event_cb(ui_ControlButton, control_button_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_ControlButton, scroll_to_top, LV_EVENT_FOCUSED, this);
		lv_obj_add_event_cb(ui_CableAddButton, add_cable_button_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_CableRemoveButton, disconnect_button_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_CablePanelAddButton, add_panel_cable_button_cb, LV_EVENT_CLICKED, this);
		lv_obj_add_event_cb(ui_CableMidiAddButton, add_midi_cable_button_cb, LV_EVENT_CLICKED, this);

		lv_obj_set_style_pad_hor(ui_MapList, ui_px(3), LV_PART_MAIN);
		lv_obj_set_style_pad_ver(ui_MapList, ui_px(3), LV_PART_MAIN);
	}

	void prepare_focus(lv_group_t *group, uint32_t width, bool patch_playing) {
		base_group = group;

		is_patch_playing = patch_playing;
		lv_obj_set_width(ui_MappingParameters, width);
		lv_hide(ui_ControlAlert);

		add_cable_popup.init(ui_MappingMenu, pane_group);
		panel_cable_popup.init(ui_MappingMenu, pane_group);
		midi_map_popup.init(ui_MappingMenu, pane_group);

		lv_obj_set_y(ui_Keyboard, ui_px(144));
	}

	void show(const DrawnElement &drawn_el) {
		patch = patches.get_view_patch();
		add_map_popup.hide();

		lv_group_remove_all_objs(pane_group);
		lv_group_set_editing(pane_group, false);

		if (patch->patch_name.length() == 0) {
			pr_warn("Patch name empty\n");
			return;
		}

		auto module_id = args.module_id;
		if (!module_id.has_value() || *module_id >= patch->module_slugs.size()) {
			pr_warn("Module has missing or invalid ID\n");
			return;
		}
		this_module_id = module_id.value();

		args.element_counts = drawn_el.gui_element.count;
		args.element_indices = drawn_el.gui_element.idx;
		args.detail_mode = true;

		auto slug = patch->module_slugs[this_module_id];
		auto alias = patch->get_module_alias(static_cast<uint16_t>(this_module_id));
		auto display_name = alias.empty() ? ModuleFactory::getModuleDisplayName(slug) : alias;

		// Knob name label
		lv_label_set_text(ui_Module_Name, display_name.data());
		auto nm = base_element(drawn_el.element).short_name;
		if (nm.size() == 0)
			nm = "(no name)";
		lv_label_set_text(ui_Element_Name, nm.data());

		drawn_element = &drawn_el;

		displayed_knobsets = 0;
		displayed_cable_endpts = 0;
		listed_connections.clear();
		disconnecting = false;
		std::visit([this](auto &el) { prepare_for_element(el); }, drawn_el.element);

		lv_show(ui_MappingParameters);

		lv_indev_set_group(lv_indev_get_next(nullptr), pane_group);

		add_map_popup.prepare_focus(pane_group, ui_MappingParameters);
		control_popup.prepare_focus(pane_group);
		lv_obj_set_parent(ui_ControlAlert, ui_MappingParameters);

		lv_group_set_wrap(pane_group, false);

		should_close = false;

		should_refresh_roller = false;

		is_visible = true;

		if (disconnecting) {
			// Keep the focused item in view (layout must be current to scroll to it)
			lv_obj_update_layout(ui_MappingParameters);
			if (auto focused = lv_group_get_focused(pane_group))
				lv_obj_scroll_to_view_recursive(focused, LV_ANIM_OFF);
		} else {
			lv_obj_scroll_to_y(ui_MappingParameters, 0, LV_ANIM_OFF);
		}
	}

	void show_control_popup(lv_group_t *parent_group, lv_obj_t *parent, const DrawnElement &drawn_el) {
		if (!control_popup.is_visible()) {
			lv_obj_set_parent(ui_ControlAlert, parent);
			control_popup.prepare_focus(parent_group);
			lv_obj_clear_state(ui_ControlButton, LV_STATE_PRESSED);
			control_popup.show(&drawn_el);
		}
	}

	void hide_control_popup() {
		control_popup.hide();
	}

	bool control_popup_visible() {
		return control_popup.is_visible();
	}

	void update_control_popup() {
		control_popup.update();
	}

	void refresh() {
		if (is_visible && drawn_element) {
			remove_all_items();
			show(*drawn_element);
		}
	}

	void hide() {
		lv_hide(ui_MappingParameters);
		lv_hide(ui_ControlAlert);
		add_map_popup.hide();
		control_popup.hide();
		keyboard_entry.hide();

		if (base_group) {
			lv_indev_set_group(lv_indev_get_next(nullptr), base_group);
		}

		remove_all_items();
		is_visible = false;
	}

	void update() {
		if (needs_refresh) {
			needs_refresh = false;
			refresh();
		}

		add_map_popup.update(params, metaparams);

		if (midi_map_popup.is_visible())
			midi_map_popup.update();

		if (is_patch_playing) {

			if (last_active_knobset != page_list.get_active_knobset()) {
				if (last_active_knobset <= map_list_items.size()) {
					//Remove active mark
					if (auto set_i = last_active_knobset + 1; set_i < map_list_items.size()) {
						if (auto obj = map_list_items[set_i]) {
							lv_obj_set_style_text_color(obj, lv_color_white(), LV_STATE_DEFAULT);
							lv_obj_set_style_text_color(obj, lv_color_white(), LV_STATE_FOCUSED);
						}
					}
				}
				if (page_list.get_active_knobset() <= map_list_items.size()) {
					//Add active mark
					if (auto set_i = page_list.get_active_knobset() + 1; set_i < map_list_items.size()) {
						if (auto obj = map_list_items[set_i]) {
							lv_obj_set_style_text_color(obj, lv_color_hex(0xFDB818), LV_STATE_DEFAULT);
							lv_obj_set_style_text_color(obj, lv_color_hex(0xFDB818), LV_STATE_FOCUSED);
						}
					}
				}
				last_active_knobset = page_list.get_active_knobset();
			}
		}
	}

	bool is_creating_map() const {
		return add_map_popup.visible;
	}

	bool wants_to_close() {
		return should_close;
	}

	bool modified_elements() {
		auto t = should_refresh_roller;
		should_refresh_roller = false;
		return t;
	}

	void back_event() {
		if (add_map_popup.visible)
			add_map_popup.hide();

		else if (control_popup.visible)
			control_popup.hide();

		else if (add_cable_popup.is_visible())
			add_cable_popup.hide();

		else if (panel_cable_popup.is_visible())
			panel_cable_popup.hide();

		else if (midi_map_popup.is_visible()) {
			midi_map_popup.back();
			if (midi_map_popup.should_close())
				midi_map_popup.hide();
		}

		else if (keyboard_entry.is_visible())
			keyboard_entry.back();

		else if (disconnecting)
			exit_disconnect_mode();

		else
			should_close = true;
	}

	// Leave disconnect mode without redrawing (e.g. the pane is closing)
	void reset_disconnect_mode() {
		disconnect_target.reset();
	}

private:
	struct ListedConnection {
		std::variant<Jack, uint32_t> endpoint; // Jack at the other end of a cable, or panel jack id
		std::string name;
	};

	struct DisconnectTarget {
		Jack jack;
		ElementType type;
	};

	void remove_all_items() {
		for (auto &obj : map_list_items) {
			// Hide now so it's out of the layout until it's actually deleted
			lv_hide(obj);
			lv_obj_del_async(obj);
		}
		map_list_items.clear();
	}

	void prepare_for_element(const BaseElement &) {
		lv_hide(ui_CableAddButton);
		lv_hide(ui_ControlButton);
		lv_hide(ui_CableRemoveButton);
		lv_hide(ui_CablePanelAddButton);
		lv_hide(ui_CableMidiAddButton);
		lv_hide(ui_MappedPanel);
	}

	//
	// Jacks
	//

	void prepare_for_element(JackInput const &el) {
		this_jack = {.module_id = (uint16_t)this_module_id, .jack_id = drawn_element->gui_element.idx.input_idx};
		this_jack_type = ElementType::Input;
		prepare_for_jack();
	}

	void prepare_for_element(JackOutput const &el) {
		this_jack = {.module_id = (uint16_t)this_module_id, .jack_id = drawn_element->gui_element.idx.output_idx};
		this_jack_type = ElementType::Output;
		prepare_for_jack();
	}

	void prepare_for_jack() {
		bool has_connections = false;

		disconnecting =
			disconnect_target && disconnect_target->jack == this_jack && disconnect_target->type == this_jack_type;

		if (this_jack_type == ElementType::Output) {
			// Internal cable: this output drives one or more virtual input jacks
			if (auto *cable = patch->find_internal_cable_with_outjack(this_jack)) {
				list_cable_inputs(cable);
				has_connections = true;
			}
			// This output may also drive one or more panel output jacks
			if (list_panel_out_cables(this_jack))
				has_connections = true;

		} else {
			// Find all connected internal cables: this input is driven by a virtual output jack
			for (auto &cable : patch->int_cables) {
				for (auto &in : cable.ins) {
					if (in == this_jack) {
						list_cable_output(cable);
						has_connections = true;
					}
				}
			}

			// This input may also be summed from one or more panel input jacks
			if (list_panel_in_cables(this_jack))
				has_connections = true;
		}

		// Nothing left to disconnect
		if (!has_connections) {
			disconnecting = false;
			disconnect_target.reset();
		}

		this_jack_has_connections = has_connections;
		prepare_jack_gui();
	}

	// Viewing an input jack: list the driving output, and co-driven inputs.
	void list_cable_output(InternalCable const &cable) {
		auto obj = list.create_cable_item(cable.out, ElementType::Output, *patch, ui_MapList);
		make_selectable_outjack_item(obj, cable.out);
		listed_connections.push_back({cable.out, cable_name(cable.out, ElementType::Output)});
	}

	// Viewing an output jack: list each virtual input it drives.
	void list_cable_inputs(InternalCable const *cable) {
		for (auto &injack : cable->ins) {
			auto obj = list.create_cable_item(injack, ElementType::Input, *patch, ui_MapList);
			make_selectable_injack_item(obj, injack);
			listed_connections.push_back({injack, cable_name(injack, ElementType::Input)});
		}
	}

	// List every panel input jack summed into `injack`
	bool list_panel_in_cables(Jack injack) {
		bool any = false;
		for (auto &panel_jack : patch->mapped_ins) {
			for (auto &in : panel_jack.ins) {
				if (in == injack) {
					auto obj = list.create_panel_in_item(panel_jack.panel_jack_id, ui_MapList, panel_jack.alias_name);
					make_selectable_panel_jack_item(obj, &panel_jack);
					listed_connections.push_back(
						{panel_jack.panel_jack_id, panel_in_name(panel_jack.panel_jack_id, panel_jack.alias_name)});
					any = true;
					break;
				}
			}
		}
		return any;
	}

	// List every panel output jack driven by `outjack`. Returns true if any were listed.
	bool list_panel_out_cables(Jack outjack) {
		bool any = false;
		for (auto &panel_jack : patch->mapped_outs) {
			if (panel_jack.out == outjack) {
				auto obj = list.create_panel_out_item(panel_jack.panel_jack_id, ui_MapList, panel_jack.alias_name);
				make_selectable_panel_jack_item(obj, &panel_jack);
				listed_connections.push_back(
					{panel_jack.panel_jack_id, panel_out_name(panel_jack.panel_jack_id, panel_jack.alias_name)});
				any = true;
			}
		}
		return any;
	}

	void prepare_jack_gui() {
		lv_hide(ui_ControlButton);
		lv_hide(ui_ControlAlert);
		lv_hide(ui_AddMapPopUp);

		if (disconnecting) {
			prepare_disconnect_gui();
			return;
		}

		if (this_jack_has_connections) {
			lv_show(ui_MappedPanel);
			lv_show(ui_CableRemoveButton);
			lv_hide(ui_MappedItemHeader);
			set_list_title("Connected To:", Gui::orange_highlight);
			lv_label_set_text(ui_CableAddLabel, "New cable");
			lv_label_set_text(ui_CableRemoveButtonLabel, "Disconnect");

		} else {
			lv_hide(ui_MappedPanel);
			lv_hide(ui_CableRemoveButton);
			lv_label_set_text(ui_CableAddLabel, "New cable");
		}
		lv_show(ui_CableAddButton);
		lv_show(ui_CablePanelAddButton);

		// MIDI can only be mapped to an input jack that has no other connections
		lv_show(ui_CableMidiAddButton, this_jack_type == ElementType::Input && !this_jack_has_connections);

		lv_group_add_obj(pane_group, ui_CableAddButton);
		lv_group_add_obj(pane_group, ui_CablePanelAddButton);
		lv_group_add_obj(pane_group, ui_CableMidiAddButton);
		lv_group_add_obj(pane_group, ui_CableRemoveButton);
		lv_group_focus_obj(ui_CableAddButton);
	}

	// Disconnect mode: the list of connections is used to pick a cable to remove
	void prepare_disconnect_gui() {
		lv_show(ui_MappedPanel);
		lv_hide(ui_MappedItemHeader);
		set_list_title("Disconnect:", Gui::light_red_highlight);

		lv_hide(ui_CableAddButton);
		lv_hide(ui_CablePanelAddButton);
		lv_hide(ui_CableMidiAddButton);

		lv_show(ui_CableRemoveButton);
		lv_label_set_text(ui_CableRemoveButtonLabel, "Cancel");

		auto remove_all = list.create_remove_all_item(ui_MapList);
		map_list_items.push_back(remove_all);
		lv_group_add_obj(pane_group, remove_all);
		lv_obj_add_event_cb(remove_all, disconnect_item_cb, LV_EVENT_CLICKED, this);

		lv_group_add_obj(pane_group, ui_CableRemoveButton);

		// Stay at the same position in the list, so the next item is ready to remove
		auto focus_idx = std::min<size_t>(disconnect_focus_idx, map_list_items.size() - 1);
		lv_group_focus_obj(map_list_items[focus_idx]);
	}

	static void set_list_title(const char *text, lv_color_t color) {
		lv_label_set_text(ui_MappedListTitle, text);
		lv_obj_set_style_text_color(ui_MappedListTitle, color, LV_PART_MAIN);
	}

	void make_selectable_panel_jack_item(lv_obj_t *obj, const MappedOutputJack *panel_jack) {
		map_list_items.push_back(obj);

		lv_group_add_obj(pane_group, obj);

		lv_obj_add_event_cb(obj, disconnecting ? disconnect_item_cb : click_panel_jack_item_cb, LV_EVENT_CLICKED, this);

		lv_obj_set_user_data(obj, PanelJackMapUserData{panel_jack->panel_jack_id, ElementType::Output});
	}

	void make_selectable_panel_jack_item(lv_obj_t *obj, const MappedInputJack *panel_jack) {
		map_list_items.push_back(obj);

		lv_group_add_obj(pane_group, obj);

		if (disconnecting)
			lv_obj_add_event_cb(obj, disconnect_item_cb, LV_EVENT_CLICKED, this);
		else if (Midi::is_midi_panel_id(panel_jack->panel_jack_id))
			lv_obj_add_event_cb(obj, add_midi_cable_button_cb, LV_EVENT_CLICKED, this);
		else
			lv_obj_add_event_cb(obj, click_panel_jack_item_cb, LV_EVENT_CLICKED, this);

		lv_obj_set_user_data(obj, PanelJackMapUserData{panel_jack->panel_jack_id, ElementType::Input});
	}

	void make_selectable_outjack_item(lv_obj_t *obj, Jack dest) {
		auto idx = ElementIndex::set_index(JackOutput{}, dest.jack_id);
		make_selectable_jack_item(obj, dest.module_id, idx);
	}

	void make_selectable_injack_item(lv_obj_t *obj, Jack dest) {
		auto idx = ElementIndex::set_index(JackInput{}, dest.jack_id);
		make_selectable_jack_item(obj, dest.module_id, idx);
	}

	void make_selectable_jack_item(lv_obj_t *obj, uint16_t module_id, ElementCount::Indices idx) {
		map_list_items.push_back(obj);
		lv_group_add_obj(pane_group, obj);

		lv_obj_add_event_cb(obj, disconnecting ? disconnect_item_cb : follow_cable_button_cb, LV_EVENT_CLICKED, this);
		lv_obj_set_user_data(obj, CableEndpointUserData{module_id, idx});
	}

	void start_new_cable() {
		auto name = get_full_element_name(this_jack.module_id, this_jack.jack_id, this_jack_type, *patch);

		gui_state.new_cable = {.jack = this_jack, .type = this_jack_type, .has_connections = this_jack_has_connections};

		notify_queue.put(
			{"Choose a jack to connect to " + std::string(name.module_name) + " " + std::string(name.element_name),
			 Notification::Priority::Status,
			 4000});

		page_list.request_new_page(PageId::PatchView, args);
	}

	static void add_cable_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		if (page->gui_state.already_displayed_cable_instructions) {
			page->start_new_cable();
		} else {
			page->add_cable_popup.show(
				[page](unsigned choice) {
					if (choice == 0) //Cancel
						return;
					page->start_new_cable();
				},
				"Navigate to the module and jack you want to patch to.",
				"Start");
		}
	}

	static void add_panel_cable_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		std::string choices;
		std::optional<unsigned> first_unpatched_jack{};

		if (page->this_jack_type == ElementType::Input) {
			unsigned num_jacks = PanelDef::NumUserFacingInJacks;
			num_jacks += Expanders::get_connected().ext_audio_connected ? AudioExpander::NumInJacks : 0;
			for (auto i = 0u; i < num_jacks; i++) {
				choices += get_panel_name(JackInput{}, i);
				if (page->patch->find_mapped_injack(i))
					choices += " (patched)";
				else if (!first_unpatched_jack.has_value())
					first_unpatched_jack = i;

				choices += "\n";
			}
		} else {
			unsigned num_jacks = PanelDef::NumUserFacingOutJacks;
			num_jacks += Expanders::get_connected().ext_audio_connected ? AudioExpander::NumOutJacks : 0;
			for (auto i = 0u; i < num_jacks; i++) {
				choices += get_panel_name(JackOutput{}, i);
				if (page->patch->find_mapped_outjack(i))
					choices += " (patched)";
				else if (!first_unpatched_jack.has_value())
					first_unpatched_jack = i;
				choices += "\n";
			}
		}
		choices.pop_back(); //remove trailing \n

		auto action = [page](unsigned choice) {
			if (choice == 0)
				return;

			AddJackMapping jackmapping{};
			jackmapping.panel_jack_id = (uint16_t)(choice - 1);

			// Module input jacks map to panel inputs, module output jacks to panel
			// outputs. If the input already has an internal cable, the panel input is
			// summed with it automatically by calc_panel_jack_connections().
			jackmapping.jack = page->this_jack;
			jackmapping.type = page->this_jack_type;

			page->patch_mod_queue.put(jackmapping);
			page->gui_state.new_cable = std::nullopt;
			page->should_close = true;
		};

		page->panel_cable_popup.show(action,
									 "Which panel jack do you want to connect to?",
									 "Connect",
									 choices.c_str(),
									 first_unpatched_jack.value_or(0));
	}

	static void add_midi_cable_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		auto name = get_full_element_name(
			page->this_jack.module_id, page->this_jack.jack_id, page->this_jack_type, *page->patch);
		std::string title = "Map MIDI to: " + name.element_name;
		page->midi_map_popup.set_header_text(title);

		std::optional<uint32_t> panel_jack_id{};
		if (auto userdata = lv_obj_get_user_data(event->target)) {
			panel_jack_id = PanelJackMapUserData(userdata).panel_jack_id;
		}

		page->midi_map_popup.show(
			[page](std::optional<MidiMappings> choice) {
				if (choice.has_value()) {
					page->notify_queue.put({"Connected to MIDI signal"});

					RemoveJackMappings remove_mapping{};
					remove_mapping.jack = page->this_jack;
					remove_mapping.type = page->this_jack_type;
					page->patch_mod_queue.put(remove_mapping);

					AddJackMapping mapping{};
					mapping.panel_jack_id = choice.value();
					mapping.jack = page->this_jack;
					mapping.type = page->this_jack_type;

					page->patch_mod_queue.put(mapping);
					page->gui_state.new_cable = std::nullopt;
					page->should_close = true;
				}
			},
			panel_jack_id);
	}

	std::string cable_name(Jack jack, ElementType type) {
		auto name = get_full_element_name(jack.module_id, jack.jack_id, type, *patch);
		return name.module_name.substr(0, 16) + " " + name.element_name.substr(0, 16);
	}

	static std::string panel_in_name(uint32_t panel_jack_id, std::string_view alias) {
		if (alias.length())
			return std::string(alias);
		else if (Midi::is_midi_panel_id(panel_jack_id))
			return get_panel_name(JackInput{}, panel_jack_id);
		else
			return "Panel " + get_panel_name(JackInput{}, panel_jack_id);
	}

	static std::string panel_out_name(uint32_t panel_jack_id, std::string_view alias) {
		return alias.length() ? std::string(alias) : "Panel " + get_panel_name(JackOutput{}, panel_jack_id);
	}

	void disconnect_all() {
		DisconnectJack disconnect{.jack = this_jack, .type = this_jack_type};
		patch_mod_queue.put(disconnect);
		gui_state.new_cable = std::nullopt;
	}

	void disconnect_one(ListedConnection const &conn) {
		if (auto *other_jack = std::get_if<Jack>(&conn.endpoint)) {
			if (this_jack_type == ElementType::Input)
				patch_mod_queue.put(RemoveInternalCable{.out = *other_jack, .in = this_jack});
			else
				patch_mod_queue.put(RemoveInternalCable{.out = this_jack, .in = *other_jack});

		} else if (auto *panel_jack_id = std::get_if<uint32_t>(&conn.endpoint)) {
			patch_mod_queue.put(
				RemoveJackMapping{.panel_jack_id = *panel_jack_id, .jack = this_jack, .type = this_jack_type});
		}

		notify_queue.put({"Disconnected " + conn.name});
		gui_state.new_cable = std::nullopt;
	}

	static void disconnect_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		// In disconnect mode, this is the Cancel button
		if (page->disconnecting) {
			page->exit_disconnect_mode();
			return;
		}

		if (page->listed_connections.size() <= 1) {
			page->disconnect_all();
			return;
		}

		// Multiple connections: let the user pick from the list which to remove
		page->disconnect_target = DisconnectTarget{page->this_jack, page->this_jack_type};
		page->disconnect_focus_idx = page->listed_connections.size(); // "Remove All"
		page->needs_refresh = true;
	}

	void exit_disconnect_mode() {
		disconnect_target.reset();
		needs_refresh = true;
	}

	// Clicked an item in disconnect mode: remove that connection, or all of them
	static void disconnect_item_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		auto &items = page->map_list_items;
		auto it = std::ranges::find(items, event->target);
		if (it == items.end())
			return;
		auto idx = std::distance(items.begin(), it);

		if (idx < std::ssize(page->listed_connections)) {
			// The patch mod triggers a refresh, which rebuilds the list without this item
			page->disconnect_one(page->listed_connections[idx]);
			page->disconnect_focus_idx = idx;
		} else {
			page->disconnect_all();
			page->disconnect_target.reset();
			page->notify_queue.put({"Disconnected all"});
		}
	}

	static void follow_cable_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		if (!event->target)
			return;

		if (auto userdata = lv_obj_get_user_data(event->target)) {
			auto endpoint = CableEndpointUserData{userdata};
			page->page_list.request_new_page(PageId::ModuleView,
											 {.patch_loc_hash = page->args.patch_loc_hash,
											  .module_id = endpoint.module_id,
											  .element_indices = endpoint.idx,
											  .detail_mode = true});
		}
	}

	//
	// Params
	//

	void prepare_for_element(const ParamElement &) {
		lv_hide(ui_CableAddButton);
		lv_hide(ui_CableRemoveButton);
		lv_hide(ui_CablePanelAddButton);
		lv_hide(ui_CableMidiAddButton);

		lv_show(ui_MappedPanel);
		lv_show(ui_MappedItemHeader);

		lv_show(ui_ControlButton, is_patch_playing);
		lv_label_set_text(ui_ControlButtonLabel, "Adjust");
		set_list_title("Mappings:", Gui::orange_highlight);

		if (is_patch_playing) {
			lv_group_add_obj(pane_group, ui_ControlButton);
		}

		// Show MIDI set first (always show, even if set is empty)
		if (!show_knobset(patch->midi_maps, PatchData::MIDIKnobSet))
			show_unmapped_knobset(PatchData::MIDIKnobSet, patch->valid_knob_set_name(PatchData::MIDIKnobSet));

		// Show all non-empty knobsets
		for (uint32_t set_i = 0; set_i < patch->knob_sets.size(); set_i++) {
			auto &set = patch->knob_sets[set_i];

			// Show non-empty knobset if it has a mapping
			// If it's not mapped, only show it if the knobset is not empty
			if (!show_knobset(set, set_i))
				show_unmapped_knobset(set_i, patch->valid_knob_set_name(set_i));
		}

		if (patch->knob_sets.size() < 8) {
			show_unmapped_knobset(patch->knob_sets.size(), "(new knobset)");
		}

		if (is_patch_playing) {
			lv_group_focus_obj(ui_ControlButton);
		}
	}

	bool show_knobset(MappedKnobSet const &set, unsigned set_i) {
		bool added_list_item = false;
		auto setname = patch->valid_knob_set_name(set_i);

		for (auto &map : set.set) {
			if (map.module_id > 0 && map.module_id < patch->module_slugs.size()) {
				if (map.param_id == drawn_element->gui_element.idx.param_idx && map.module_id == this_module_id) {
					bool is_active = is_patch_playing && set_i == page_list.get_active_knobset();
					auto obj = list.create_param_map_list_item(map, setname, ui_MapList, is_active);
					make_selectable_knobset_item(obj, set_i, map.panel_knob_id);
					lv_obj_add_event_cb(obj, edit_map_button_cb, LV_EVENT_CLICKED, this);
					added_list_item = true;
				}
			}
		}
		return added_list_item;
	}

	void show_unmapped_knobset(unsigned set_i, const char *setname) {
		bool is_active = is_patch_playing && set_i == page_list.get_active_knobset();
		auto obj = list.create_unmapped_list_item(setname, ui_MapList, is_active);
		make_selectable_knobset_item(obj, set_i, std::nullopt);
		lv_obj_add_event_cb(obj, add_map_button_cb, LV_EVENT_CLICKED, this);
	}

	void make_selectable_knobset_item(lv_obj_t *obj, uint16_t set_i, std::optional<uint16_t> mapped_panel_id) {
		map_list_items.push_back(obj);
		lv_group_add_obj(pane_group, obj);
		lv_group_focus_obj(obj);

		auto user_data = ModuleParamUserData{set_i, drawn_element->gui_element.idx.param_idx};
		lv_obj_set_user_data(obj, user_data);
	}

	//
	// AltParams
	//
	void prepare_for_element(const AltParamElement &) {
		lv_hide(ui_CableAddButton);
		lv_hide(ui_CableRemoveButton);
		lv_hide(ui_CablePanelAddButton);
		lv_hide(ui_CableMidiAddButton);

		lv_hide(ui_MappedPanel);
		lv_hide(ui_MappedItemHeader);

		lv_show(ui_ControlButton, is_patch_playing);
		lv_label_set_text(ui_ControlButtonLabel, "Adjust");

		if (is_patch_playing) {
			lv_group_add_obj(pane_group, ui_ControlButton);
			lv_group_focus_obj(ui_ControlButton);
		}
	}

	//
	// LightElement
	//
	void prepare_for_element(const LightElement &) {
		lv_hide(ui_CableAddButton);
		lv_hide(ui_CableRemoveButton);
		lv_hide(ui_CablePanelAddButton);
		lv_hide(ui_CableMidiAddButton);

		lv_hide(ui_MappedPanel);
		lv_hide(ui_MappedItemHeader);

		lv_hide(ui_ControlButton);
	}

	static void edit_map_button_cb(lv_event_t *event) {
		if (!event || !event->user_data || !event->target)
			return;
		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		if (!event->target)
			return;

		if (auto user_data = lv_obj_get_user_data(event->target)) {

			auto [set_id, param_id] = ModuleParamUserData::unpack(user_data);

			uint32_t knobset_id = set_id == 0xFFFF ? PatchData::MIDIKnobSet : set_id;

			page->page_list.update_state(PageId::ModuleView, page->args);
			page->page_list.request_new_page(PageId::KnobMap,
											 {.patch_loc_hash = page->args.patch_loc_hash,
											  .module_id = page->this_module_id,
											  .mappedknob_id = param_id,
											  .view_knobset_id = knobset_id});
		}
	}

	static void add_map_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;
		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		uint32_t knobset_id = 0;
		auto obj = event->target;

		if (auto user_data = lv_obj_get_user_data(obj)) {
			auto [set_i, _] = ModuleParamUserData::unpack(user_data);
			knobset_id = set_i == 0xFFFF ? PatchData::MIDIKnobSet : set_i;
		} else {
			pr_err("Knob set id not set in item userdata\n");
			return;
		}

		// Clear all CC events
		if (knobset_id == PatchData::MIDIKnobSet) {
			page->params.last_midi_cc.num = -1;
		}

		auto module_id = page->drawn_element->gui_element.module_idx;
		auto param_id = page->drawn_element->gui_element.idx.param_idx;
		page->metaparams.ext_buttons_high_events = 0;
		page->metaparams.ext_buttons_low_events = 0;
		page->add_map_popup.show(knobset_id, param_id, module_id, page->patch);
	}

	static void scroll_to_top(lv_event_t *event) {
		if (event->target == ui_ControlButton) {
			lv_obj_scroll_to_y(ui_MappingParameters, 0, LV_ANIM_ON);
		}
	}

	static void control_button_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;

		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);

		if (event->target == ui_ControlButton) {
			lv_obj_clear_state(ui_ControlButton, LV_STATE_PRESSED);
			page->control_popup.show(page->drawn_element);
		}
	}

	static void click_panel_jack_item_cb(lv_event_t *event) {
		if (!event || !event->user_data)
			return;

		auto page = static_cast<ModuleViewMappingPane *>(event->user_data);
		if (!lv_obj_has_flag(ui_Keyboard, LV_OBJ_FLAG_HIDDEN))
			return;

		auto userdata = lv_obj_get_user_data(event->target);
		if (!userdata)
			return;

		page->show_jack_alias_keyboard(PanelJackMapUserData(userdata), event->target);
	}

	void show_jack_alias_keyboard(PanelJackMapUserData panelmap, lv_obj_t *obj) {
		if (!panelmap.is_valid)
			return;

		if (lv_obj_get_child_cnt(obj) < 2) {
			pr_err("show_jack_alias_keyboard(): object is corrupted\n");
			return;
		}

		auto alias_text_obj = lv_obj_get_child(obj, 1);
		if (!lv_obj_has_class(alias_text_obj, &lv_textarea_class)) {
			return;
		}

		keyboard_entry.prepare_focus(ui_MappingMenu, pane_group);
		keyboard_entry.show_keyboard(alias_text_obj, [panelmap = panelmap, this](std::string_view text) {
			if (panelmap.is_input)
				patch->set_panel_in_alias(panelmap.panel_jack_id, text);
			else
				patch->set_panel_out_alias(panelmap.panel_jack_id, text);

			should_refresh_roller = true;
			patches.mark_view_patch_modified();
		});
	}

	uint32_t last_active_knobset = 0;

	lv_group_t *base_group = nullptr;
	lv_group_t *pane_group = nullptr;

	const DrawnElement *drawn_element = nullptr;
	bool is_patch_playing = false;
	bool should_close = false;
	PatchData *patch;
	ParamsMidiState &params;
	MetaParams &metaparams;

	PageArguments &args;
	PageList &page_list;
	NotificationQueue &notify_queue;
	GuiState &gui_state;

	unsigned this_module_id = 0;
	unsigned displayed_knobsets = 0;
	unsigned displayed_cable_endpts = 0;

	MappingPaneList list;
	AddMapPopUp add_map_popup;
	ManualControlPopUp control_popup;

	std::vector<lv_obj_t *> map_list_items;

	Jack this_jack{};
	ElementType this_jack_type{};
	bool this_jack_has_connections = false;

	// Each cable or panel/MIDI mapping listed under "Connected To:", in the same order
	std::vector<ListedConnection> listed_connections;

	// Disconnect mode: set while the user is picking connections of this jack to remove
	std::optional<DisconnectTarget> disconnect_target;
	bool disconnecting = false; // showing the disconnect list for the current element
	unsigned disconnect_focus_idx = 0;
	bool needs_refresh = false;

	ConfirmPopup add_cable_popup;
	ChoicePopup panel_cable_popup;
	MidiMapPopup midi_map_popup;
	PatchModQueue &patch_mod_queue;

	OpenPatchManager &patches;

	bool is_visible = false;
	bool should_refresh_roller = false;

	KeyboardEntry keyboard_entry;
};

} // namespace MetaModule
