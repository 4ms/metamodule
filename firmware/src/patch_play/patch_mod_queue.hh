#pragma once
#include "gui/elements/element_type.hh"
#include "patch/module_type_slug.hh"
#include "patch/patch.hh"
#include "util/lockfree_fifo_spsc.hh"
#include <string>
#include <variant>

namespace MetaModule
{

struct ChangeKnobSet {
	unsigned knobset_num;
};

struct SetStaticParam {
	StaticParam param;
};

struct AddMapping {
	MappedKnob map;
	uint32_t set_id{};
};

struct ModifyMapping {
	MappedKnob map;
	uint32_t set_id{};
};

struct RemoveMapping {
	MappedKnob map;
	uint32_t set_id{};
};

// Removes a knob set if it has no mappings (unless it's the only knob set)
struct RemoveEmptyKnobSet {
	uint32_t set_id{};
};

struct AddMidiMap {
	MappedKnob map;
};

struct AddInternalCable {
	Jack out;
	Jack in;
};

// Removes all mappings and cables
struct DisconnectJack {
	Jack jack;
	ElementType type;
};

struct RemoveJackMappings {
	Jack jack;
	ElementType type;
};

// Removes one input from an internal cable
struct RemoveInternalCable {
	Jack out;
	Jack in;
};

// Removes one panel (or MIDI) mapping to a jack
struct RemoveJackMapping {
	// Full width: MIDI mappings carry channel and port bits above the jack id
	uint32_t panel_jack_id;
	Jack jack;
	ElementType type;
};

struct AddJackMapping {
	// Full width: MIDI mappings carry channel and port bits above the jack id
	uint32_t panel_jack_id;
	Jack jack;
	ElementType type;
};

struct CalibrationOnOff {
	bool enable;
};

struct SetChanCalibration {
	float slope{1.f};
	float offset{0.f};
	uint16_t channel{};
	bool is_input{};
};

struct SetMidiPolyNum {
	// User-set max poly channels: 0 = Auto (compute from cables), 1-8 = hard-set
	uint16_t poly_num;
};

struct LoadModuleState {
	uint16_t module_id;
	std::string data;
};

struct SetModuleBypass {
	uint16_t module_id;
	bool bypassed;
};

// Attach conn.right_module_id as the right-side expander of conn.left_module_id
struct AddExpander {
	ExpanderConnection conn;
};

struct RemoveExpander {
	ExpanderConnection conn;
};

using PatchModRequest = std::variant<SetStaticParam,
									 AddMapping,
									 ModifyMapping,
									 RemoveMapping,
									 RemoveEmptyKnobSet,
									 AddMidiMap,
									 ChangeKnobSet,
									 AddInternalCable,
									 AddJackMapping,
									 DisconnectJack,
									 RemoveJackMappings,
									 RemoveInternalCable,
									 RemoveJackMapping,
									 CalibrationOnOff,
									 SetChanCalibration,
									 SetMidiPolyNum,
									 LoadModuleState,
									 SetModuleBypass,
									 AddExpander,
									 RemoveExpander>;

using PatchModQueue = LockFreeFifoSpsc<PatchModRequest, 128>;

} // namespace MetaModule
