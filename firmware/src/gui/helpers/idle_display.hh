#pragma once
#include "CoreModules/elements/elements.hh"
#include "CoreModules/moduleFactory.hh"
#include "gui/helpers/module_name.hh"
#include "gui/pages/module_view/element_layout.hh"
#include "patch_file/patch_location.hh"
#include "patch/patch_data.hh"
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace MetaModule
{

// A graphic display that the module view lists and can show full-screen, and so can be the
// patch's Idle Display. Tiny displays are treated as lights (see ModView::is_light_only), and
// unnamed elements are not listed.
inline DynamicGraphicDisplay const *fullscreen_display(Element const &el) {
	auto display = std::get_if<DynamicGraphicDisplay>(&el);
	if (display && (display->width_mm >= 5 || display->height_mm >= 5) && display->short_name.size())
		return display;
	return nullptr;
}

inline unsigned count_fullscreen_displays(ModuleInfoView const &info) {
	unsigned count = 0;
	for (auto const &el : info.elements) {
		if (fullscreen_display(el))
			count++;
	}
	return count;
}

// Index in info.elements of the display an Idle Display entry refers to, or nullopt if there's
// no such full-screen display. Entries with a position (from VCV Rack) match the display whose
// top-left corner is nearest, within 1mm.
inline std::optional<unsigned> find_idle_display_element(ModuleInfoView const &info, IdleDisplay const &ss) {
	constexpr float Tolerance_mm = 1.f;

	std::optional<unsigned> found{};
	float best_dist = Tolerance_mm;

	for (auto i = 0u; i < info.elements.size() && i < info.indices.size(); i++) {
		auto display = fullscreen_display(info.elements[i]);
		if (!display)
			continue;

		if (!ss.position_mm) {
			if (info.indices[i].light_idx == ss.light_id)
				return i;
			continue;
		}

		bool centered = display->coords == Coords::Center;
		float left = centered ? display->x_mm - display->width_mm / 2 : display->x_mm;
		float top = centered ? display->y_mm - display->height_mm / 2 : display->y_mm;
		float dist = std::max(std::abs(left - ss.position_mm->first), std::abs(top - ss.position_mm->second));

		if (dist <= best_dist) {
			best_dist = dist;
			found = i;
		}
	}

	return found;
}

// The display a patch's Idle Display entry refers to
struct ResolvedIdleDisplay {
	uint16_t module_id;
	unsigned element_idx; // in the module's elements
	ElementCount::Indices indices;
	float width_mm;
	float height_mm;
};

// The patch's Idle Display, if it has one that matches a display of its module
inline std::optional<ResolvedIdleDisplay> resolve_idle_display(PatchData const &patch) {
	auto ss = patch.find_idle_display();
	if (!ss || ss->module_id >= patch.module_slugs.size())
		return std::nullopt;

	auto info = ModuleFactory::getModuleInfo(patch.module_slugs[ss->module_id]);
	auto i = find_idle_display_element(info, *ss);
	if (!i)
		return std::nullopt;

	auto display = fullscreen_display(info.elements[*i]);
	return ResolvedIdleDisplay{
		.module_id = ss->module_id,
		.element_idx = *i,
		.indices = info.indices[*i],
		.width_mm = display->width_mm,
		.height_mm = display->height_mm,
	};
}

// The display's name as the module view lists it: its custom name if it has one, or else the
// first line of its own name
inline std::string display_name(PatchData const &patch, ResolvedIdleDisplay const &display) {
	using namespace std::literals;

	auto slug = patch.module_slugs[display.module_id];
	if (auto name = custom_element_name(slug, display.element_idx); name.size())
		return std::string{name};

	auto name = base_element(ModuleFactory::getModuleInfo(slug).elements[display.element_idx]).short_name;
	return std::string{name.substr(0, name.find_first_of("\n\0"sv))};
}

// e.g. "Djembe Waveform": the module's name and the display's
inline std::string idle_display_full_name(PatchData const &patch, ResolvedIdleDisplay const &display) {
	return module_display_name(patch, display.module_id) + " " + display_name(patch, display);
}

// Notification for when the patch's Idle Display is set
inline std::string idle_display_message(PatchData const &patch) {
	auto display = resolve_idle_display(patch);
	if (!display)
		return "Idle Display: None";

	return "Idle Display: '" + display_name(patch, *display) + "' on " + module_display_name(patch, display->module_id);
}

// Light index of the patch's Idle Display, if it matches a display of its module
inline std::optional<uint16_t> idle_display_light_idx(PatchData const &patch) {
	if (auto resolved = resolve_idle_display(patch))
		return resolved->indices.light_idx;
	return std::nullopt;
}

// Decides when to check whether a playing patch's Idle Display can be found: once for each patch
// and Idle Display entry, so changing the entry (e.g. sending the patch again from VCV Rack with a
// different display) checks again, but an unchanged one isn't checked every frame
class IdleDisplayCheck {
public:
	bool needs_check(PatchLocHash loc_hash, std::optional<IdleDisplay> const &entry) {
		if (checked && checked_loc_hash == loc_hash && same_entry(checked_entry, entry))
			return false;

		checked = true;
		checked_loc_hash = loc_hash;
		checked_entry = entry;
		return true;
	}

	// Check again next time, e.g. after the patch is reloaded
	void reset() {
		checked = false;
	}

private:
	static bool same_entry(std::optional<IdleDisplay> const &a, std::optional<IdleDisplay> const &b) {
		if (!a || !b)
			return !a && !b;
		return a->module_id == b->module_id && a->light_id == b->light_id && a->position_mm == b->position_mm;
	}

	bool checked = false;
	PatchLocHash checked_loc_hash{};
	std::optional<IdleDisplay> checked_entry{};
};

} // namespace MetaModule
