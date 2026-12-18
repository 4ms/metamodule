#pragma once
#include "conf/p1_pins.hh"
#include "core_m33/expander_controls.hh"
#include "core_m7/panel_leds.hh"
#include "drivers/pin.hh"
#include "drivers/rotary_fsm.hh"
#include "params/metaparams.hh"
#include "util/debouncer.hh"
#include <array>
#include <cstdint>

namespace MetaModule
{

// p1's panel controls, for PanelControls (prox's M7): MP2's PanelControls' inputs (core_m33/panel_controls.hh).
//
// MP2 reads them from an interrupt on the SAI's frame clock. prox's M7 has no frame clock (the A53s' SAI3 drives
// it), so tick() runs from a 2kHz timer (SysTick) instead:
// - the knob encoders and the buttons on the four control expanders (MP2's ExpanderControls, over the I2Cs'
//   interrupt-driven transfers: each expander is read at 1kHz, as on MP2)
// - the nav encoder and its button, Back, the control encoder and its button, the gate inputs (sampled directly)
// - the headphone amp, as MP2's: on (HP_SHUTDOWN low) only while headphones are plugged in (HP_SENSE high, debounced)
//
// update_metaparams() passes them on as MP2 does: the nav encoder (MP1's rotary), Back (MP1's button 0), BUT1-8
// (MP1's first Button Expander), and the knob encoders' clicks. And (prox only) NAV1-6, PLAY and KNOBSET as the GUI's
// function buttons, and the control encoder and its button. It runs from the HSEM interrupt (PanelControls'
// fill_param_block()), at the timer's priority, so the two don't preempt each other.
//
// For bring-up (there's no screen yet), process() (main loop) reports every control's changes on the console.
//
// process() also lights the button LEDs as the GUI asks (panel_leds.hh): their drivers are on an expander bus.
class PanelInputs {
public:
	// Main context: the expanders' I2Cs, and the timer (at this interrupt priority)
	void start(uint32_t irq_pri1, uint32_t irq_pri2);

	// The timer interrupt
	void tick();

	// The HSEM interrupt
	void update_metaparams(MetaParams &metaparams);
	uint8_t gate_ins() const {
		return (gate_in_1.is_high() ? 0b01 : 0b00) | (gate_in_2.is_high() ? 0b10 : 0b00);
	}

	// Main loop: resets an expander bus that stopped, and reports changes
	void process();

private:
	static constexpr uint32_t TickHz = 2000;

	void update_rotary(MetaParams &metaparams);
	void update_button_expander(MetaParams &metaparams);
	void update_function_buttons(MetaParams &metaparams);
	void update_encoders(MetaParams &metaparams);
	void print_changes();

	ExpanderControls expanders;
	PanelLeds leds;

	// (p1 has no pull-ups on them: the pads')
	mdrivlib::Pin nav_a{P1Pins::NavEncA, mdrivlib::PinMode::Input, mdrivlib::PinPull::Up};
	mdrivlib::Pin nav_b{P1Pins::NavEncB, mdrivlib::PinMode::Input, mdrivlib::PinPull::Up};
	mdrivlib::Pin nav_but{P1Pins::NavEncBut, mdrivlib::PinMode::Input, mdrivlib::PinPull::Up};
	mdrivlib::Pin back_but{P1Pins::BackBut, mdrivlib::PinMode::Input, mdrivlib::PinPull::Up};
	mdrivlib::Pin ctl_a{P1Pins::CtlEncA, mdrivlib::PinMode::Input, mdrivlib::PinPull::Up};
	mdrivlib::Pin ctl_b{P1Pins::CtlEncB, mdrivlib::PinMode::Input, mdrivlib::PinPull::Up};
	mdrivlib::Pin ctl_but{P1Pins::CtlEncBut, mdrivlib::PinMode::Input, mdrivlib::PinPull::Up};
	// (The jacks drive them, with 100k pull-downs: no pull here)
	mdrivlib::Pin gate_1{P1Pins::GateIn1, mdrivlib::PinMode::Input, mdrivlib::PinPull::None};
	mdrivlib::Pin gate_2{P1Pins::GateIn2, mdrivlib::PinMode::Input, mdrivlib::PinPull::None};
	// HP_SENSE: high = plugged in (it needs the pad's pull-up). HP_SHUTDOWN: low = amp on (high since boot:
	// board_pads.hh. Making the pad an output keeps that level).
	mdrivlib::Pin hp_sense_pin{P1Pins::HpSense, mdrivlib::PinMode::Input, mdrivlib::PinPull::Up};
	mdrivlib::Pin hp_shutdown_pin{P1Pins::HpShutdown, mdrivlib::PinMode::Output};

	// Buttons are active low. As MP2's (RotaryEnc<..., NavEncB, NavEncA>): B is the FSM's A, and vice versa.
	mdrivlib::RotaryEncDetails::RotaryFSM<mdrivlib::RotaryFullStep> nav_rotary;
	mdrivlib::RotaryEncDetails::RotaryFSM<mdrivlib::RotaryFullStep> ctl_rotary;
	Debouncer<> nav_button;
	Debouncer<> back_button;
	Debouncer<> ctl_button;
	Debouncer<> gate_in_1;
	Debouncer<> gate_in_2;

	// Sampled every HpSenseTicks (1ms, as MP2), so the debouncer needs ~12ms of no bouncing
	static constexpr uint32_t HpSenseTicks = TickHz / 1000;
	uint32_t hp_sense_ctr = 0;
	Debouncer<> hp_sense;
	volatile bool headphones_plugged = false;
	bool printed_headphones_plugged = false;
	void update_headphone_amp();
	bool rotary_moved_while_pressed = false;
	int32_t nav_motion = 0; // tick() -> update_metaparams()
	int32_t ctl_motion = 0; // tick() -> update_metaparams()
	volatile int32_t nav_encoder_pos = 0;
	volatile int32_t ctl_encoder_pos = 0;

	// update_encoders(): the knob encoders' positions sent so far
	std::array<int32_t, ExpanderControls::NumEncoders> sent_enc_positions{};

	// print_changes(): what it last reported (levels, so it doesn't take the events the GUI gets)
	int32_t printed_nav_encoder_pos = 0;
	int32_t printed_ctl_encoder_pos = 0;
	std::array<int32_t, ExpanderControls::NumEncoders> printed_enc_positions{};
	uint32_t printed_direct = 0;  // bits: nav button, Back, control encoder button, gate in 1, gate in 2
	uint32_t printed_buttons = 0; // bit n: Controls::Button n
	uint32_t printed_enc_buttons = 0;
	uint32_t direct_levels() const;
};

} // namespace MetaModule
