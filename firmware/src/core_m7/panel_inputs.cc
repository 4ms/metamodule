#include "panel_inputs.hh"
#include "drivers/interrupt_control.hh"
#include "drivers/stm32xx.h"
#include "patch-serial/patch/panels/medium/button_expander_defs.hh"
#include <algorithm>
#include <cstdio>

extern "C" uint32_t SystemCoreClock;

namespace MetaModule
{

namespace
{
PanelInputs *ticked = nullptr;

// In Controls::Button order (as MP2's PanelControls)
constexpr std::array<const char *, ExpanderControls::NumButtons> ButtonNames{
	"BUT1", "BUT2", "BUT3", "BUT4", "BUT5", "BUT6", "BUT7", "BUT8",
	"NAV1", "NAV2", "NAV3", "NAV4", "NAV5", "NAV6", "KNOBSET", "PLAY",
};

constexpr std::array<const char *, 5> DirectNames{"Nav encoder button", "Back", "CTLENC button", "GateIn1", "GateIn2"};
} // namespace

} // namespace MetaModule

// The Cortex-M7's SysTick (the startup's handler is weak): PanelInputs' timer
extern "C" void SysTick_Handler() {
	if (MetaModule::ticked)
		MetaModule::ticked->tick();
}

namespace MetaModule
{

void PanelInputs::start(uint32_t irq_pri1, uint32_t irq_pri2) {
	expanders.start();

	ticked = this;
	SysTick_Config(SystemCoreClock / TickHz);
	mdrivlib::InterruptControl::set_irq_priority(SysTick_IRQn, irq_pri1, irq_pri2);
}

void PanelInputs::tick() {
	// Active low: pressed (or turned to) = low
	nav_rotary.update(!nav_b.read_raw(), !nav_a.read_raw());
	if (auto m = nav_rotary.read_position(); m != 0) {
		nav_motion += m;
		nav_encoder_pos = nav_encoder_pos + m;
	}
	ctl_rotary.update(!ctl_b.read_raw(), !ctl_a.read_raw());
	if (auto m = ctl_rotary.read_position(); m != 0) {
		ctl_motion += m;
		ctl_encoder_pos = ctl_encoder_pos + m;
	}

	nav_button.register_state(!nav_but.read_raw());
	back_button.register_state(!back_but.read_raw());
	ctl_button.register_state(!ctl_but.read_raw());
	gate_in_1.register_state(gate_1.read_raw());
	gate_in_2.register_state(gate_2.read_raw());

	update_headphone_amp();

	expanders.tick();
}

// As MP2's PanelControls::update_headphone_amp()
void PanelInputs::update_headphone_amp() {
	if (++hp_sense_ctr < HpSenseTicks)
		return;
	hp_sense_ctr = 0;

	hp_sense.register_state(hp_sense_pin.read_raw());

	if (hp_sense.just_went_high()) {
		hp_shutdown_pin.low();
		headphones_plugged = true;
	}
	if (hp_sense.just_went_low()) {
		hp_shutdown_pin.high();
		headphones_plugged = false;
	}
}

void PanelInputs::update_metaparams(MetaParams &metaparams) {
	update_rotary(metaparams);
	metaparams.meta_buttons[0].transfer_events(back_button);
	update_button_expander(metaparams);
	update_function_buttons(metaparams);
	update_encoders(metaparams);

	metaparams.ctl_encoder_button.transfer_events(ctl_button);
	metaparams.ctl_encoder.motion = ctl_motion;
	ctl_motion = 0;
}

// Same as MP2's PanelControls::update_rotary() (MP1's Controls::update_rotary())
void PanelInputs::update_rotary(MetaParams &metaparams) {
	if (nav_button.is_just_pressed()) {
		rotary_moved_while_pressed = false;
		metaparams.rotary_button.register_rising_edge();
	}

	if (nav_button.is_just_released()) {
		if (rotary_moved_while_pressed) {
			metaparams.rotary_button.reset();
		} else {
			metaparams.rotary_button.register_falling_edge();
		}
	}
	metaparams.rotary_button.set_state_no_events(nav_button.is_pressed());

	int new_rotary_motion = nav_motion;
	nav_motion = 0;
	bool pressed = nav_button.is_pressed();
	metaparams.rotary.motion = pressed ? 0 : new_rotary_motion;
	metaparams.rotary_pushed.motion = pressed ? new_rotary_motion : 0;
	// If the rotary was turned at any point since the button was pressed
	rotary_moved_while_pressed |= pressed && (new_rotary_motion != 0);
}

// Same as MP2's: BUT1-8 act as MP1's first Button Expander (bit n is BUTn+1). They're always there.
void PanelInputs::update_button_expander(MetaParams &metaparams) {
	using Expander::Button::NumButtonsPerExpander;
	static_assert(unsigned(Controls::Button::But8) == NumButtonsPerExpander - 1);

	metaparams.button_exp_connected = 0b1;
	metaparams.ext_buttons_high_events = 0;
	metaparams.ext_buttons_low_events = 0;

	for (unsigned i = 0; i < NumButtonsPerExpander; i++) {
		auto &but = expanders.button(i);
		if (but.just_went_high())
			metaparams.ext_buttons_high_events |= (1 << i);
		if (but.just_went_low())
			metaparams.ext_buttons_low_events |= (1 << i);
	}
}

// NAV1-6, PLAY and KNOBSET: the GUI's function buttons
void PanelInputs::update_function_buttons(MetaParams &metaparams) {
	using enum Controls::Button;
	constexpr std::array<std::pair<FunctionButton, Controls::Button>, NumFunctionButtons> buttons{{
		{FunctionButton::Nav1, Nav1},
		{FunctionButton::Nav2, Nav2},
		{FunctionButton::Nav3, Nav3},
		{FunctionButton::Nav4, Nav4},
		{FunctionButton::Nav5, Nav5},
		{FunctionButton::Nav6, Nav6},
		{FunctionButton::Play, Play},
		{FunctionButton::KnobSet, Knobset},
	}};

	for (auto [fb, but] : buttons)
		metaparams.function_button(fb).transfer_events(expanders.button(unsigned(but)));
}

// Same as MP2's: the knob encoders ENC1..16, their clicks since the last block
void PanelInputs::update_encoders(MetaParams &metaparams) {
	static_assert(PanelDef::NumEncoders == ExpanderControls::NumEncoders);

	for (unsigned i = 0; i < ExpanderControls::NumEncoders; i++) {
		int32_t clicks = expanders.encoder_position(i) - sent_enc_positions[i];
		clicks = std::clamp<int32_t>(clicks, INT8_MIN, INT8_MAX);
		metaparams.encoder_clicks.clicks[i] = clicks;
		sent_enc_positions[i] += clicks;
	}
}

void PanelInputs::process() {
	expanders.process();
	leds.process(expanders);
	print_changes();
}

uint32_t PanelInputs::direct_levels() const {
	return (nav_button.is_high() ? 1 << 0 : 0) | (back_button.is_high() ? 1 << 1 : 0) |
		   (ctl_button.is_high() ? 1 << 2 : 0) | (gate_in_1.is_high() ? 1 << 3 : 0) |
		   (gate_in_2.is_high() ? 1 << 4 : 0);
}

// Prints the controls whose bit changed since it last printed (name(i) names bit i)
static void report_levels(uint32_t now, uint32_t &printed, unsigned count, auto name) {
	for (unsigned i = 0; i < count; i++) {
		if (((now ^ printed) >> i) & 1)
			printf("%s %s\n", name(i), (now >> i) & 1 ? "on" : "off");
	}
	printed = now;
}

void PanelInputs::print_changes() {
	report_levels(direct_levels(), printed_direct, DirectNames.size(), [](unsigned i) { return DirectNames[i]; });

	uint32_t buttons = 0;
	for (unsigned i = 0; i < ExpanderControls::NumButtons; i++)
		buttons |= expanders.button(i).is_high() ? 1 << i : 0;
	report_levels(buttons, printed_buttons, ButtonNames.size(), [](unsigned i) { return ButtonNames[i]; });

	uint32_t enc_buttons = 0;
	for (unsigned i = 0; i < ExpanderControls::NumEncoders; i++)
		enc_buttons |= expanders.encoder_button(i).is_high() ? 1 << i : 0;
	report_levels(enc_buttons, printed_enc_buttons, ExpanderControls::NumEncoders, [](unsigned i) {
		static char name[16];
		snprintf(name, sizeof name, "ENC%u button", i + 1);
		return name;
	});

	for (unsigned i = 0; i < ExpanderControls::NumEncoders; i++) {
		if (int32_t pos = expanders.encoder_position(i); pos != printed_enc_positions[i]) {
			printf("ENC%u %+ld (%ld)\n", i + 1, long(pos - printed_enc_positions[i]), long(pos));
			printed_enc_positions[i] = pos;
		}
	}

	if (int32_t pos = nav_encoder_pos; pos != printed_nav_encoder_pos) {
		printf("NAVENC %+ld (%ld)\n", long(pos - printed_nav_encoder_pos), long(pos));
		printed_nav_encoder_pos = pos;
	}
	if (int32_t pos = ctl_encoder_pos; pos != printed_ctl_encoder_pos) {
		printf("CTLENC %+ld (%ld)\n", long(pos - printed_ctl_encoder_pos), long(pos));
		printed_ctl_encoder_pos = pos;
	}

	if (bool hp = headphones_plugged; hp != printed_headphones_plugged) {
		printf("Headphones %s: amp %s\n", hp ? "plugged in" : "unplugged", hp ? "on" : "off");
		printed_headphones_plugged = hp;
	}
}

} // namespace MetaModule
