#pragma once
#include "CoreModules/elements/elements.hh"
#include "CoreModules/moduleFactory.hh"
#include "gui/helpers/module_name.hh"
#include "gui/pages/page_args.hh"
#include "patch/patch_data.hh"
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace MetaModule
{

// The patch's Idle Display is stored in the patch as its "selected display".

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

// First line of a display's name
inline std::string_view display_name(Element const &el) {
	using namespace std::literals;
	auto name = base_element(el).short_name;
	return name.substr(0, name.find_first_of("\n\0"sv));
}

inline std::string selected_display_message(PatchData const &pd, uint16_t module_id, Element const &el) {
	auto name = display_name(el);

	std::string msg = "Idle Display: ";
	if (name.size())
		msg += "'" + std::string{name} + "' on ";
	return msg + module_display_name(pd, module_id);
}

// Index in info.elements of the display an Idle Display entry refers to, or nullopt if there's
// no such full-screen display. Entries with a position (from VCV Rack) match the display whose
// top-left corner is nearest, within 1mm.
inline std::optional<unsigned> find_selected_display_element(ModuleInfoView const &info, SelectedDisplay const &ss) {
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
struct ResolvedSelectedDisplay {
	uint16_t module_id;
	ElementCount::Indices indices;
	std::string name; // e.g. "Djembe Waveform": the module's name and the display's
};

// The patch's Idle Display, if it has one that matches a display of its module
inline std::optional<ResolvedSelectedDisplay> resolve_selected_display(PatchData const &patch) {
	auto ss = patch.find_selected_display();
	if (!ss || ss->module_id >= patch.module_slugs.size())
		return std::nullopt;

	auto info = ModuleFactory::getModuleInfo(patch.module_slugs[ss->module_id]);
	auto i = find_selected_display_element(info, *ss);
	if (!i)
		return std::nullopt;

	auto name = module_display_name(patch, ss->module_id);
	if (auto el_name = display_name(info.elements[*i]); el_name.size())
		name += " " + std::string{el_name};

	return ResolvedSelectedDisplay{.module_id = ss->module_id, .indices = info.indices[*i], .name = name};
}

// Light index of the patch's Idle Display, if it matches a display of its module
inline std::optional<uint16_t> selected_display_light_idx(PatchData const &patch) {
	if (auto resolved = resolve_selected_display(patch))
		return resolved->indices.light_idx;
	return std::nullopt;
}

// Page arguments to show the patch's Idle Display on the FullscreenGraphic page,
// or nullopt if it has none, or it no longer matches a display of that module
inline std::optional<PageArguments> selected_display_page_args(PatchData const &patch, PatchLocHash patch_loc_hash) {
	auto ss = patch.find_selected_display();
	if (!ss || ss->module_id >= patch.module_slugs.size())
		return std::nullopt;

	auto info = ModuleFactory::getModuleInfo(patch.module_slugs[ss->module_id]);
	auto i = find_selected_display_element(info, *ss);
	if (!i)
		return std::nullopt;

	auto display = fullscreen_display(info.elements[*i]);
	return PageArguments{
		.patch_loc_hash = patch_loc_hash,
		.module_id = ss->module_id,
		.element_indices = info.indices[*i],
		.element_mm = std::pair<float, float>{display->width_mm, display->height_mm},
		.screensaver_mode = true,
	};
}

// Decides when to check whether a playing patch's Idle Display can be found: once for each patch
// and Idle Display entry, so changing the entry (e.g. sending the patch again from VCV Rack with a
// different display) checks again, but an unchanged one isn't checked every frame
class SelectedDisplayCheck {
public:
	bool needs_check(PatchLocHash loc_hash, std::optional<SelectedDisplay> const &entry) {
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
	static bool same_entry(std::optional<SelectedDisplay> const &a, std::optional<SelectedDisplay> const &b) {
		if (!a || !b)
			return !a && !b;
		return a->module_id == b->module_id && a->light_id == b->light_id && a->position_mm == b->position_mm;
	}

	bool checked = false;
	PatchLocHash checked_loc_hash{};
	std::optional<SelectedDisplay> checked_entry{};
};

} // namespace MetaModule
