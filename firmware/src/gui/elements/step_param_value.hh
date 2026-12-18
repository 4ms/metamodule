#pragma once
#include "CoreModules/elements/elements.hh"
#include "util/overloaded.hh"
#include <algorithm>
#include <cmath>
#include <optional>
#include <variant>

namespace MetaModule
{

// A param's value after turning a control (e.g. the Control encoder) by `clicks`, stepping as the manual control popup
// does at its coarsest. `value` is the param's value (0..1), or for an Encoder, its unbounded value. Returns nullopt
// for an element that turning doesn't change (e.g. a momentary button).
inline std::optional<float> step_param_value(Element const &element, float value, int clicks) {
	constexpr float CoarseSteps = 100.f; // ManualControlPopUp's Coarse

	auto step_continuous = [&](Pot const &pot) -> std::optional<float> {
		// The popup steps by one displayed unit when the value looks like a plain integer
		float steps = (pot.display_mult > 1 && pot.display_mult != 100 && pot.display_base == 0 && pot.units == "") ?
						  pot.display_mult :
						  CoarseSteps;
		return std::clamp(value + clicks / steps, 0.f, 1.f);
	};

	auto step_positions = [&](float num_steps) -> std::optional<float> {
		if (num_steps < 1)
			return std::nullopt;
		auto pos = std::round(value * num_steps) + clicks;
		return std::clamp(pos, 0.f, num_steps) / num_steps;
	};

	return std::visit(
		overloaded{
			[](BaseElement const &) -> std::optional<float> { return std::nullopt; },
			[&](ParamElement const &) { return step_positions(CoarseSteps); },
			[&](Pot const &pot) { return step_continuous(pot); },
			[&](KnobSnapped const &knob) {
				return knob.num_pos > 0 ? step_positions(knob.max_value - knob.min_value) : step_continuous(knob);
			},
			[&](Switch const &sw) { return step_positions(sw.num_pos - 1.f); },
			[&](Button const &) { return step_positions(1); },
			[](MomentaryButton const &) -> std::optional<float> { return std::nullopt; },
			// As the popup: 10 / its Coarse range per step, unbounded
			[&](Encoder const &) -> std::optional<float> { return value + clicks * (10.f / CoarseSteps); },
			[&](AltParamContinuous const &) -> std::optional<float> {
				return std::clamp(value + clicks / CoarseSteps, 0.f, 1.f);
			},
			[&](AltParamChoice const &choice) { return step_positions(choice.num_pos - 1.f); },
		},
		element);
}

} // namespace MetaModule
