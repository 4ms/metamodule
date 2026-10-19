#include "gui/helpers/screensaver_display.hh"
#include "gui/pages/module_view/module_view.hh"
#include "params/param_num_positions.hh"

namespace MetaModule
{

void ModuleViewPage::handle_quick_assign() {
	const DrawnElement *current_element = get_highlighted_element();

	if (!current_element) {
		return;
	}

	bool is_param = std::visit(overloaded{
								   [](BaseElement const &el) { return false; },
								   [](ParamElement const &el) { return true; },
								   [](AltParamElement const &el) { return false; },
							   },
							   current_element->element);

	bool is_input_jack = std::holds_alternative<JackInput>(current_element->element);
	bool is_output_jack = std::holds_alternative<JackOutput>(current_element->element);

	quickmap_rotary_button.register_state(metaparams.rotary_button.is_pressed());

	// Clear events when the button is first pressed
	if (quickmap_rotary_button.is_just_pressed()) {
		metaparams.ext_buttons_high_events = 0;
		screensaver_toggled_this_press = false;

		if (gui_state.midi_quick_mapping_mode) {
			params.last_midi_cc.num = -1;
			params.last_midi_note.num = -1;
		}

		// Clear all events
		for (auto &knob : params.knobs) {
			knob.changed = false;
		}
	}

	if (quickmap_rotary_button.is_pressed()) {
		if (is_param) {
			// Parameter quick assign: hold encoder + wiggle knob
			for (unsigned i = 0; auto &knob : params.knobs) {
				if (knob.did_change()) {
					perform_knob_assign(i, current_element);
					roller_hover.force_redraw();
					return;
				}
				i++;
			}

			// Button expander quick assign
			if (auto firstbit = std::countr_zero(metaparams.ext_buttons_high_events); firstbit < 32) {
				metaparams.ext_buttons_high_events = 0;
				perform_knob_assign(firstbit + FirstButton, current_element);
			}

			// Push+turn to adjust param manually
			if (auto motion = metaparams.rotary_pushed.use_motion(); motion != 0) {
				// Only the playing patch can be adjusted
				if (is_patch_playloaded) {
					mapping_pane.show_control_popup(group, ui_ElementRollerPanel, *current_element);
					lv_arc_set_value(ui_ControlArc, lv_arc_get_value(ui_ControlArc) + motion);
					lv_event_send(ui_ControlArc, LV_EVENT_VALUE_CHANGED, nullptr);
					quick_control_mode = true;
				}
				suppress_next_click = true;
			}

			if (gui_state.midi_quick_mapping_mode) {
				// MIDI CC quick assign: hold encoder + send MIDI CC
				auto &cc = params.last_midi_cc;
				if (cc.num >= 0) {
					perform_midi_assign(MidiCC0 + cc.num, current_element);
					roller_hover.force_redraw();
					cc.num = -1; // Clear the flag
					return;
				}

				// MIDI Note quick assign: hold encoder + send MIDI note
				auto &note = params.last_midi_note;
				if (note.num >= 0) {
					perform_midi_assign(MidiGateNote0 + note.num, current_element);
					roller_hover.force_redraw();
					note.num = -1; // Clear the flag
					return;
				}
			}
		}

		// Jack quick assign: push+turn encoder
		else if (is_input_jack || is_output_jack)
		{
			if (auto motion = metaparams.rotary_pushed.use_motion(); motion != 0) {
				ElementType jack_type = is_input_jack ? ElementType::Input : ElementType::Output;
				if (cycle_port_selection(current_element, motion, jack_type))
					perform_jack_assign(current_element, jack_type);
				roller_hover.force_redraw();
				return;
			}
		}

		// Screensaver quick assign: push+turn encoder toggles it, once per press
		else if (fullscreen_display(current_element->element))
		{
			if (auto motion = metaparams.rotary_pushed.use_motion(); motion != 0) {
				suppress_next_click = true;
				if (!screensaver_toggled_this_press) {
					screensaver_toggled_this_press = true;
					if (is_assigned_screensaver(*current_element))
						remove_screensaver();
					else
						assign_screensaver(*current_element);
					roller_hover.force_redraw();
				}
				return;
			}
		}

	} else {
		if (quick_control_mode && mapping_pane.control_popup_visible()) {
			quick_control_mode = false;
			mapping_pane.hide_control_popup();
		}
	}
}

void ModuleViewPage::handle_encoder_back_removal() {
	const DrawnElement *current_element = get_highlighted_element();

	if (!current_element) {
		return;
	}

	bool is_param = std::visit(overloaded{
								   [](BaseElement const &el) { return false; },
								   [](ParamElement const &el) { return true; },
								   [](AltParamElement const &el) { return false; },
							   },
							   current_element->element);

	bool is_input_jack = std::holds_alternative<JackInput>(current_element->element);
	bool is_output_jack = std::holds_alternative<JackOutput>(current_element->element);

	Jack module_jack;

	if (is_param) {
		// Remove parameter mappings
		uint16_t module_id = (uint16_t)current_element->gui_element.module_idx;
		uint16_t param_id = (uint16_t)current_element->gui_element.idx.param_idx;

		remove_mappings(module_id, param_id, PatchData::MIDIKnobSet);

		// Remove the knob set if that was its last mapping
		if (remove_mappings(module_id, param_id, active_knobset))
			module_mods.put(RemoveEmptyKnobSet{.set_id = active_knobset});

	} else if (is_input_jack) {
		// Remove Input jack mappings
		module_jack = {.module_id = (uint16_t)current_element->gui_element.module_idx,
					   .jack_id = (uint16_t)current_element->gui_element.idx.input_idx};

		module_mods.put(RemoveJackMappings{.jack = module_jack, .type = ElementType::Input});

	} else if (is_output_jack) {
		// Remove output jack mappings
		module_jack = {.module_id = (uint16_t)current_element->gui_element.module_idx,
					   .jack_id = (uint16_t)current_element->gui_element.idx.output_idx};

		module_mods.put(RemoveJackMappings{.jack = module_jack, .type = ElementType::Output});

	} else if (is_assigned_screensaver(*current_element)) {
		remove_screensaver();

	} else
		return;

	suppress_next_click = true;
	roller_hover.force_redraw();
}

const DrawnElement *ModuleViewPage::get_highlighted_element() {
	if (auto drawn_idx = get_drawn_idx(cur_selected)) {
		return &drawn_elements[*drawn_idx];
	}
	return nullptr;
}

bool ModuleViewPage::remove_mappings(uint16_t module_id, uint16_t param_id, unsigned target_knobset) {
	bool found = false;

	auto *knob_set = (target_knobset == PatchData::MIDIKnobSet) ? &patch->midi_maps.set :
					 (target_knobset < patch->knob_sets.size()) ? &patch->knob_sets[target_knobset].set :
																  nullptr;

	if (knob_set) {
		for (auto const &mapping : *knob_set) {
			if (mapping.module_id == module_id && mapping.param_id == param_id) {
				module_mods.put(RemoveMapping{.map = mapping, .set_id = target_knobset});
				found = true;
			}
		}
	}

	return found;
}

void ModuleViewPage::perform_knob_assign(uint16_t knob_id, const DrawnElement *element) {
	if (!element)
		return;

	auto module_id = (uint16_t)element->gui_element.module_idx;
	auto param_id = (uint16_t)element->gui_element.idx.param_idx;

	// Check to see if the knob is already mapped to this parameter
	// Ignore it if so
	if (active_knobset < patch->knob_sets.size()) {
		for (auto const &mapping : patch->knob_sets[active_knobset].set) {
			if (mapping.panel_knob_id == knob_id && mapping.module_id == module_id && mapping.param_id == param_id) {
				return;
			}
		}
	}

	// Remove all non-midi mappings to this param
	remove_mappings(module_id, param_id, active_knobset);

	auto map = MappedKnob{
		.panel_knob_id = knob_id,
		.module_id = module_id,
		.param_id = param_id,
		.min = 0.f,
		.max = 1.f,
	};
	map.curve_type = default_curve_type(map, *patch);

	// Queue the modification - this will be processed by handle_patch_mods() which will
	// update the patch data and call refresh() automatically
	module_mods.put(AddMapping{.map = map, .set_id = active_knobset});

	// Suppress the next click to prevent unwanted mapping pane opening
	suppress_next_click = true;
}

void ModuleViewPage::perform_midi_assign(uint16_t midi_id, const DrawnElement *element) {
	if (!element) {
		return;
	}

	uint16_t module_id = (uint16_t)element->gui_element.module_idx;
	uint16_t param_id = (uint16_t)element->gui_element.idx.param_idx;

	// Remove all MIDI mappings to this param
	remove_mappings(module_id, param_id, PatchData::MIDIKnobSet);

	auto map = MappedKnob{
		.panel_knob_id = midi_id,
		.module_id = module_id,
		.param_id = param_id,
		.curve_type = MappedKnob::Normal,
		.midi_chan = 0, // 0 = all channels
		.min = 0.f,
		.max = 1.f,
	};
	map.curve_type = default_curve_type(map, *patch);

	module_mods.put(AddMidiMap{.map = map});

	// Suppress the next click to prevent unwanted mapping pane opening
	suppress_next_click = true;
}

bool ModuleViewPage::cycle_port_selection(const DrawnElement *element, int motion, ElementType jack_type) {
	if (motion != 1 && motion != -1)
		return false;

	if (jack_type == ElementType::Input) {
		// Check if this jack has an internal cable attached
		// In that case, do not allow mapping to a panel jack since that violates the One Output rule
		if (patch->find_internal_cable_with_injack(
				Jack{.module_id = element->gui_element.module_idx, .jack_id = element->gui_element.idx.input_idx}))
		{
			return false;
		}

		unsigned total_ports = PanelDef::NumUserFacingInJacks;
		if (Expanders::get_connected().ext_audio_connected) {
			total_ports += AudioExpander::NumInJacks;
		}

		if (selected_input_port == 0)
			selected_input_port += total_ports;
		selected_input_port = (selected_input_port + motion) % total_ports;

	} else if (jack_type == ElementType::Output) {
		unsigned total_ports = PanelDef::NumUserFacingOutJacks;
		if (Expanders::get_connected().ext_audio_connected) {
			total_ports += AudioExpander::NumOutJacks;
		}

		if (selected_output_port == 0)
			selected_output_port += total_ports;
		selected_output_port = ((int)selected_output_port + motion) % total_ports;
	}
	return true;
}

void ModuleViewPage::perform_jack_assign(const DrawnElement *element, ElementType jack_type) {
	if (!element) {
		return;
	}

	Jack module_jack;
	uint16_t selected_port;

	if (jack_type == ElementType::Input) {
		module_jack = {.module_id = (uint16_t)element->gui_element.module_idx,
					   .jack_id = (uint16_t)element->gui_element.idx.input_idx};
		selected_port = selected_input_port;
	} else {
		module_jack = {.module_id = (uint16_t)element->gui_element.module_idx,
					   .jack_id = (uint16_t)element->gui_element.idx.output_idx};
		selected_port = selected_output_port;
	}

	// Always disconnect existing connection first
	module_mods.put(RemoveJackMappings{.jack = module_jack, .type = jack_type});

	// Create new mapping to the selected port
	AddJackMapping mapping{.panel_jack_id = selected_port, .jack = module_jack, .type = jack_type};

	module_mods.put(mapping);

	// Suppress the next click to prevent unwanted mapping pane opening
	suppress_next_click = true;
}

} // namespace MetaModule
