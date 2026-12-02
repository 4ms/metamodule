#pragma once
#include "patch/patch_data.hh"
#include <algorithm>
#include <cstdint>

namespace MetaModule
{

// Removes a knob set if it has no mappings.
// The only remaining knob set is never removed.
// Returns true if the knob set was removed.
inline bool remove_empty_knobset(PatchData &pd, uint32_t set_id) {
	if (set_id >= pd.knob_sets.size() || pd.knob_sets.size() <= 1)
		return false;

	if (!pd.knob_sets[set_id].set.empty())
		return false;

	pd.knob_sets.erase(pd.knob_sets.begin() + set_id);
	return true;
}

// Returns the index that refers to the same knob set after another knob set is removed.
// If the index referred to the removed knob set, then it refers to the one that took its place.
constexpr uint32_t knobset_idx_after_removal(uint32_t idx, uint32_t removed_idx, uint32_t num_remaining) {
	if (idx > removed_idx)
		idx--;

	return num_remaining > 0 ? std::min(idx, num_remaining - 1) : 0;
}

} // namespace MetaModule
