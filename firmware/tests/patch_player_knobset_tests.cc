#include "doctest.h"
#include "patch_play/patch_player.hh"
#include "stubs/test_module.hh"
#include "yaml_to_patch.hh"
#include <string>

// Removing a knob set from a playing patch: the player's cached knob maps and
// active knob set must be re-indexed to match the knob sets in the patch data.

namespace
{
constexpr MetaModule::ModuleInfoView KnobsetTestModuleInfo{.width_hp = 8};

const bool registered =
	MetaModule::ModuleFactory::registerModuleType("KnobsetTestModule", TestModule::create, KnobsetTestModuleInfo, "");

// Knob Set 1: knob 0 -> module 1 param 0
// Knob Set 2: knob 1 -> module 1 param 1
// Knob Set 3: knob 1 -> module 2 param 2, knob 2 -> module 2 param 3
// clang-format off
const std::string patchyml{R"(PatchData:
  patch_name: knobset_removal_test
  module_slugs:
    0: '4msCompany:HubMedium'
    1: 'KnobsetTestModule'
    2: 'KnobsetTestModule'
  int_cables: []
  mapped_ins: []
  mapped_outs: []
  static_knobs: []
  mapped_knobs:
    - name: 'Set A'
      set:
        - panel_knob_id: 0
          module_id: 1
          param_id: 0
          curve_type: 0
          min: 0
          max: 1
    - name: 'Set B'
      set:
        - panel_knob_id: 1
          module_id: 1
          param_id: 1
          curve_type: 0
          min: 0
          max: 1
    - name: 'Set C'
      set:
        - panel_knob_id: 1
          module_id: 2
          param_id: 2
          curve_type: 0
          min: 0
          max: 1
        - panel_knob_id: 2
          module_id: 2
          param_id: 3
          curve_type: 0
          min: 0
          max: 1
  midi_maps:
    name: MIDI
    set: []
)"};
// clang-format on

TestModule *test_module(MetaModule::PatchPlayer &player, unsigned module_id) {
	return dynamic_cast<TestModule *>(player.modules[module_id].get());
}

// Turn a panel knob to a value (twice, so catchup mode doesn't matter)
void turn_knob(MetaModule::PatchPlayer &player, unsigned panel_knob_id, float val) {
	player.set_panel_param(panel_knob_id, val < 0.5f ? val + 0.1f : val - 0.1f);
	player.set_panel_param(panel_knob_id, val);
}

} // namespace

TEST_CASE("PatchPlayer: removing an empty knob set") {
	REQUIRE(registered);

	MetaModule::PatchData pd;
	REQUIRE(yaml_string_to_patch(patchyml, pd));

	MetaModule::PatchPlayer player;
	REQUIRE(player.load_patch(pd).success);
	REQUIRE(player.get_knob_sets().size() == 3);
	REQUIRE(test_module(player, 1));
	REQUIRE(test_module(player, 2));

	auto set_b_map = pd.knob_sets[1].set[0];

	SUBCASE("Does not remove a knob set with mappings") {
		CHECK_FALSE(player.remove_knobset_if_empty(1));
		CHECK(player.get_knob_sets().size() == 3);
	}

	SUBCASE("Removing all mappings does not remove the knob set by itself") {
		player.remove_mapped_knob(1, set_b_map);
		CHECK(player.get_knob_sets().size() == 3);
		CHECK(player.get_knob_sets()[1].set.size() == 0);
	}

	SUBCASE("Removing a knob set below the active one: same knob set stays active") {
		player.set_active_knob_set(2); // Set C
		player.remove_mapped_knob(1, set_b_map);

		CHECK(player.remove_knobset_if_empty(1));

		REQUIRE(player.get_knob_sets().size() == 2);
		CHECK(player.get_knob_sets()[1].name.is_equal("Set C"));
		CHECK(player.get_active_knob_set() == 1);

		// Cached knob maps shifted down with the knob sets
		auto &knobconns = player.get_knobconns();
		REQUIRE(knobconns[1][1].size() == 1);
		CHECK(knobconns[1][1][0].map.module_id == 2);
		CHECK(knobconns[1][1][0].map.param_id == 2);
		REQUIRE(knobconns[1][2].size() == 1);
		CHECK(knobconns[1][2][0].map.param_id == 3);
		for (auto &knob : knobconns[2])
			CHECK(knob.size() == 0);

		// Panel knob 1 still controls Set C's mapping
		turn_knob(player, 1, 0.25f);
		CHECK(test_module(player, 2)->params[2] == doctest::Approx(0.25f));
		CHECK(test_module(player, 1)->params[1] == 0.f);
	}

	SUBCASE("Removing the active knob set: the one before it becomes active") {
		player.set_active_knob_set(1); // Set B
		player.remove_mapped_knob(1, set_b_map);

		CHECK(player.remove_knobset_if_empty(1));

		CHECK(player.get_knob_sets().size() == 2);
		CHECK(player.get_active_knob_set() == 0);

		// Panel knob 0 controls Set A's mapping
		turn_knob(player, 0, 0.75f);
		CHECK(test_module(player, 1)->params[0] == doctest::Approx(0.75f));
	}

	SUBCASE("Removing a knob set above the active one: nothing changes for the active knob set") {
		player.set_active_knob_set(0);
		for (auto const &map : pd.knob_sets[2].set)
			player.remove_mapped_knob(2, map);

		CHECK(player.remove_knobset_if_empty(2));

		CHECK(player.get_knob_sets().size() == 2);
		CHECK(player.get_knob_sets()[1].name.is_equal("Set B"));
		CHECK(player.get_active_knob_set() == 0);
		REQUIRE(player.get_knobconns()[1][1].size() == 1);
		CHECK(player.get_knobconns()[1][1][0].map.param_id == 1);
	}

	for (auto i = 0; i < 16; i++)
		player.update_patch();

	player.unload_patch();
}
