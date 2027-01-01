#include "doctest.h"
#include "gui/helpers/idle_display.hh"
#include <array>

using namespace MetaModule;

namespace
{

constexpr auto NoIdx = ElementCount::Indices::NoElementMarker;

Element display(std::string_view name, float x, float y, float w, float h, Coords coords = Coords::TopLeft) {
	DynamicGraphicDisplay el{};
	el.short_name = name;
	el.x_mm = x;
	el.y_mm = y;
	el.width_mm = w;
	el.height_mm = h;
	el.coords = coords;
	return el;
}

ElementCount::Indices light(uint16_t idx) {
	return {.param_idx = NoIdx, .light_idx = idx, .input_idx = NoIdx, .output_idx = NoIdx};
}

// Display 0 at (2,10), a tiny display at (20,10), Display 1 at (2,40) given by its center
const std::array<Element, 4> elements{
	display("Display 0", 2, 10, 30, 20),
	Knob{},
	display("Tiny", 20, 10, 2, 2),
	display("Display 1", 17, 50, 30, 20, Coords::Center),
};
const std::array<ElementCount::Indices, 4> indices{light(1024), ElementCount::Indices{}, light(1025), light(1026)};

ModuleInfoView info() {
	return {.width_hp = 10, .elements = elements, .indices = indices};
}

} // namespace

TEST_CASE("find_idle_display_element by light id") {
	CHECK(find_idle_display_element(info(), {.module_id = 1, .light_id = 1026}) == 3u);
	CHECK(find_idle_display_element(info(), {.module_id = 1, .light_id = 1024}) == 0u);

	// Not full-screen capable
	CHECK_FALSE(find_idle_display_element(info(), {.module_id = 1, .light_id = 1025}));
	// Unknown
	CHECK_FALSE(find_idle_display_element(info(), {.module_id = 1, .light_id = 7}));
}

TEST_CASE("find_idle_display_element by position") {
	auto at = [](float x, float y) {
		return IdleDisplay{.module_id = 1, .position_mm = std::pair{x, y}};
	};

	CHECK(find_idle_display_element(info(), at(2, 10)) == 0u);
	CHECK(find_idle_display_element(info(), at(2.6f, 9.4f)) == 0u);

	// Center coords are compared by their top-left corner (17-15, 50-10)
	CHECK(find_idle_display_element(info(), at(2, 40)) == 3u);

	// More than 1mm away
	CHECK_FALSE(find_idle_display_element(info(), at(3.5f, 10)));

	// A tiny display at that spot is not a candidate
	CHECK_FALSE(find_idle_display_element(info(), at(20, 10)));
}

TEST_CASE("IdleDisplayCheck checks once per patch and Idle Display entry") {
	IdleDisplayCheck check;
	PatchLocHash patch_a{"a.yml", Volume::SDCard};
	PatchLocHash patch_b{"b.yml", Volume::SDCard};
	IdleDisplay by_light{.module_id = 1, .light_id = 1024};
	IdleDisplay by_position{.module_id = 1, .position_mm = std::pair{2.f, 10.f}};

	CHECK(check.needs_check(patch_a, by_light));
	CHECK_FALSE(check.needs_check(patch_a, by_light));

	// Same file, different entry (e.g. sent again from VCV Rack with another display chosen)
	CHECK(check.needs_check(patch_a, by_position));
	CHECK_FALSE(check.needs_check(patch_a, by_position));
	CHECK(check.needs_check(patch_a, IdleDisplay{.module_id = 1, .position_mm = std::pair{20.f, 10.f}}));
	CHECK(check.needs_check(patch_a, IdleDisplay{.module_id = 2, .position_mm = std::pair{20.f, 10.f}}));

	// Entry removed, then added back
	CHECK(check.needs_check(patch_a, std::nullopt));
	CHECK_FALSE(check.needs_check(patch_a, std::nullopt));
	CHECK(check.needs_check(patch_a, by_light));

	// Another patch with the same entry
	CHECK(check.needs_check(patch_b, by_light));
	CHECK_FALSE(check.needs_check(patch_b, by_light));

	// Reloaded
	check.reset();
	CHECK(check.needs_check(patch_b, by_light));
	CHECK_FALSE(check.needs_check(patch_b, by_light));
}

namespace
{

// Registers a module with the displays above and these custom names, and returns a patch with it as module 1
PatchData patch_with_module(std::string slug, std::vector<ElementName> names) {
	ModuleFactory::registerModuleType("IdleTest", slug, [] { return std::unique_ptr<CoreProcessor>{}; }, info(), "");
	ModuleFactory::setElementNames("IdleTest", slug, std::move(names));

	PatchData pd;
	pd.module_slugs.push_back("4msCompany:HubMedium");
	pd.module_slugs.push_back(("IdleTest:" + slug).c_str());
	pd.set_module_alias(1, "My Module");
	return pd;
}

std::string full_name(PatchData const &pd) {
	auto resolved = resolve_idle_display(pd);
	REQUIRE(resolved);
	return idle_display_full_name(pd, *resolved);
}

} // namespace

TEST_CASE("Idle Display names without custom names") {
	auto pd = patch_with_module("Plain", {});
	CHECK(idle_display_message(pd) == "Idle Display: None");

	pd.set_idle_display(1, 1026);
	CHECK(idle_display_message(pd) == "Idle Display: 'Display 1' on My Module");
	CHECK(full_name(pd) == "My Module Display 1");
}

TEST_CASE("Idle Display names use the custom names from plugin-mm.json") {
	auto pd = patch_with_module("Custom",
								{
									{ElementRef::parse("Display 0"), "Readout"},
									{ElementRef::parse("light:1026"), "Scope"},
									{ElementRef::parse("Display 1"), "Ignored: named already"},
								});

	pd.set_idle_display(1, 1024);
	CHECK(idle_display_message(pd) == "Idle Display: 'Readout' on My Module");
	CHECK(full_name(pd) == "My Module Readout");

	pd.set_idle_display(1, 1026);
	CHECK(idle_display_message(pd) == "Idle Display: 'Scope' on My Module");
	CHECK(full_name(pd) == "My Module Scope");
}

TEST_CASE("Idle Display names use only the first line of a multi-line name") {
	static const std::array<Element, 1> multiline{display("Wave\nform", 0, 0, 10, 10)};
	static const std::array<ElementCount::Indices, 1> multiline_indices{light(1024)};
	ModuleFactory::registerModuleType("IdleTest",
									  "Multiline",
									  [] { return std::unique_ptr<CoreProcessor>{}; },
									  {.width_hp = 10, .elements = multiline, .indices = multiline_indices},
									  "");
	PatchData pd;
	pd.module_slugs.push_back("4msCompany:HubMedium");
	pd.module_slugs.push_back("IdleTest:Multiline");
	pd.set_module_alias(1, "My Module");
	pd.set_idle_display(1, 1024);
	CHECK(idle_display_message(pd) == "Idle Display: 'Wave' on My Module");
}
