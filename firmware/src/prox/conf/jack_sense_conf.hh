#pragma once
#include "conf/panel_conf.hh"
#include <cstdint>
#include <optional>

// Jack sense: which bit of the TCA9555 U1212 reading is which panel jack.
// (The expander's address and INT pin are in jack_sense_expander_conf.hh)
//
// The pro p1 jack layout matches the medium panel: 6 audio ins, 2 gate ins, 8 outs.
//
// Polarity: on prox's p1 (the SOM adapter's), a populated jack's pin reads 1 when it's patched, 0 when it's not
// (verified 2026-12-17 on Ins 1-2 and Outs 1, 2, 7, 8). An unpopulated jack's pin reads 1 (the expander's pull-up).
// MP2's conf (src/pro/conf) has the opposite, as MP1. The M7 publishes 1 = patched either way, which is what
// jack_is_patched() expects (core_m7/panel_controls.cc).
constexpr bool jack_sense_pin_high_when_patched = true;

// Bit in the 16-bit expander reading (port 0 = bits 0-7, port 1 = bits 8-15) for each panel jack
// U1212: P00 GATEIN1, P01 GATEIN2, P02 In5, P03 In6, P04 In3, P05 In4, P06 In1, P07 In2,
//        P10 OUT8, P11 OUT7, P12 OUT6, P13 OUT5, P14 OUT4, P15 OUT3, P16 OUT2, P17 OUT1
constexpr unsigned jacksense_pin_order[16] = {
	/*in*/ 6, 7, 4, 5, 2, 3, /*gate in*/ 0, 1, /*out*/ 15, 14, 13, 12, 11, 10, 9, 8};

constexpr inline bool jack_is_patched(uint32_t jack_sense_reading, unsigned panel_jack_idx) {
	return (jack_sense_reading >> jacksense_pin_order[panel_jack_idx]) & 1;
}

constexpr inline std::optional<unsigned> main_jacksense_output_bit(unsigned panel_outjack_idx) {
	if (PanelDef::is_main_panel_output(panel_outjack_idx))
		return jacksense_pin_order[panel_outjack_idx + PanelDef::NumUserFacingInJacks];
	else
		return {};
}

constexpr inline std::optional<unsigned> main_jacksense_input_bit(unsigned panel_injack_idx) {
	if (PanelDef::is_main_panel_input(panel_injack_idx))
		return jacksense_pin_order[panel_injack_idx];
	else
		return {};
}
