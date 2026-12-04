#include "doctest.h"
#include "patch-serial/yaml_to_patch.hh"
#include "patch_play/knobset_removal.hh"
#include "patch_play/patch_player.hh"
#include "stubs/test_module.hh"
#include <string>

namespace
{

// Knob A is mapped to a different param in each of the three knob sets
MetaModule::PatchData three_knobset_patch() {
	// clang-format off
	std::string patchyml{R"(
PatchData:
  patch_name: knobset_removal
  module_slugs:
    0: HubMedium
    1: TestModule
    2: TestModule
  int_cables:
  mapped_ins:
  mapped_outs:
  static_knobs:
  mapped_knobs:
    - name: 'First'
      set:
        - panel_knob_id: 0
          module_id: 1
          param_id: 0
          curve_type: 0
          min: 0
          max: 1
    - name: 'Second'
      set:
        - panel_knob_id: 0
          module_id: 1
          param_id: 1
          curve_type: 0
          min: 0
          max: 1
    - name: 'Third'
      set:
        - panel_knob_id: 0
          module_id: 2
          param_id: 2
          curve_type: 0
          min: 0
          max: 1
  midi_maps:
  midi_poly_num: 0
  midi_poly_num_setting: 0
  midi_poly_mode: 0
  midi_pitchwheel_range: 1
  mapped_lights: []
  vcvModuleStates: []
  suggested_samplerate: 0
  suggested_blocksize: 0
  bypassed_modules: []
  module_aliases: []
)"};
	// clang-format on

	MetaModule::PatchData pd;
	yaml_string_to_patch(patchyml, pd);
	return pd;
}

float module_param(MetaModule::PatchPlayer &player, unsigned module_id, unsigned param_id) {
	auto mod = dynamic_cast<TestModule *>(player.modules[module_id].get());
	REQUIRE(mod);
	return mod->get_param(param_id);
}

// Moves panel knob A, so that whichever param it's mapped to in the active knob set follows it
void turn_knob_a(MetaModule::PatchPlayer &player) {
	player.set_panel_param(0, 0.25f);
	player.set_panel_param(0, 0.5f);
	player.set_panel_param(0, 0.75f);
}

} // namespace

TEST_CASE("remove_empty_knobset: only removes knob sets with no mappings") {
	auto pd = three_knobset_patch();
	REQUIRE(pd.knob_sets.size() == 3);

	SUBCASE("A knob set with mappings is kept") {
		CHECK_FALSE(MetaModule::remove_empty_knobset(pd, 1));
		CHECK(pd.knob_sets.size() == 3);
	}

	SUBCASE("An out of range knob set, or the MIDI knob set, is ignored") {
		CHECK_FALSE(MetaModule::remove_empty_knobset(pd, 3));
		CHECK_FALSE(MetaModule::remove_empty_knobset(pd, MetaModule::PatchData::MIDIKnobSet));
		CHECK(pd.knob_sets.size() == 3);
	}

	SUBCASE("An empty knob set is removed, and the later ones move down") {
		pd.knob_sets[1].set.clear();

		CHECK(MetaModule::remove_empty_knobset(pd, 1));

		REQUIRE(pd.knob_sets.size() == 2);
		CHECK(pd.knob_sets[0].name.is_equal("First"));
		CHECK(pd.knob_sets[1].name.is_equal("Third"));
	}

	SUBCASE("The only knob set is kept even when it's empty") {
		pd.knob_sets.resize(1);
		pd.knob_sets[0].set.clear();

		CHECK_FALSE(MetaModule::remove_empty_knobset(pd, 0));
		CHECK(pd.knob_sets.size() == 1);
	}
}

TEST_CASE("knobset_idx_after_removal") {
	using MetaModule::knobset_idx_after_removal;

	// Knob sets before the removed one keep their index
	CHECK(knobset_idx_after_removal(0, 1, 2) == 0);

	// Knob sets after the removed one move down
	CHECK(knobset_idx_after_removal(2, 1, 2) == 1);
	CHECK(knobset_idx_after_removal(2, 0, 2) == 1);

	// The removed knob set is replaced by the one that took its place...
	CHECK(knobset_idx_after_removal(1, 1, 2) == 1);
	CHECK(knobset_idx_after_removal(0, 0, 2) == 0);

	// ...or by the last one, if it was the last
	CHECK(knobset_idx_after_removal(2, 2, 2) == 1);
}

TEST_CASE("PatchPlayer removes a knob set after its last mapping is removed") {
	auto pd = three_knobset_patch();

	MetaModule::PatchPlayer player;
	player.load_patch(pd);

	auto const &knobconns = player.get_knobconns();
	REQUIRE(knobconns[0][0].size() == 1);
	REQUIRE(knobconns[1][0].size() == 1);
	REQUIRE(knobconns[2][0].size() == 1);

	SUBCASE("A knob set that still has mappings is not removed") {
		player.remove_empty_knob_set(1);

		CHECK(knobconns[1][0].size() == 1);
		CHECK(knobconns[1][0][0].map.param_id == 1);
		CHECK(knobconns[2][0].size() == 1);
	}

	SUBCASE("The mappings of the later knob sets move down") {
		player.remove_mapped_knob(1, pd.knob_sets[1].set[0]);
		player.remove_empty_knob_set(1);

		CHECK(knobconns[0][0].size() == 1);
		CHECK(knobconns[0][0][0].map.param_id == 0);

		REQUIRE(knobconns[1][0].size() == 1);
		CHECK(knobconns[1][0][0].map.module_id == 2);
		CHECK(knobconns[1][0][0].map.param_id == 2);

		CHECK(knobconns[2][0].size() == 0);
	}

	SUBCASE("The active knob set stays active when an earlier one is removed") {
		player.set_active_knob_set(2);

		player.remove_mapped_knob(1, pd.knob_sets[1].set[0]);
		player.remove_empty_knob_set(1);

		turn_knob_a(player);
		CHECK(module_param(player, 2, 2) == doctest::Approx(0.75f));
		CHECK(module_param(player, 1, 0) == 0.f);
		CHECK(module_param(player, 1, 1) == 0.f);
	}

	SUBCASE("The active knob set stays active when a later one is removed") {
		player.set_active_knob_set(0);

		player.remove_mapped_knob(1, pd.knob_sets[1].set[0]);
		player.remove_empty_knob_set(1);

		turn_knob_a(player);
		CHECK(module_param(player, 1, 0) == doctest::Approx(0.75f));
		CHECK(module_param(player, 1, 1) == 0.f);
		CHECK(module_param(player, 2, 2) == 0.f);
	}

	SUBCASE("Removing the active knob set activates the one that takes its place") {
		player.set_active_knob_set(1);

		player.remove_mapped_knob(1, pd.knob_sets[1].set[0]);
		player.remove_empty_knob_set(1);

		turn_knob_a(player);
		CHECK(module_param(player, 2, 2) == doctest::Approx(0.75f));
		CHECK(module_param(player, 1, 0) == 0.f);
		CHECK(module_param(player, 1, 1) == 0.f);
	}

	SUBCASE("Removing the active knob set when it's the last one activates the new last one") {
		player.set_active_knob_set(2);

		player.remove_mapped_knob(2, pd.knob_sets[2].set[0]);
		player.remove_empty_knob_set(2);

		turn_knob_a(player);
		CHECK(module_param(player, 1, 1) == doctest::Approx(0.75f));
		CHECK(module_param(player, 1, 0) == 0.f);
		CHECK(module_param(player, 2, 2) == 0.f);
	}
}
