#pragma once
#include "gui/pages/page_list.hh"
#include "patch/patch_data.hh"
#include "patch_play/patch_mod_queue.hh"

namespace MetaModule
{

// Removes a knob set from the view patch if it has no mappings, and sends the
// same change to the patch player if the patch is playing.
// Returns true if the knob set was removed.
inline bool remove_knobset_if_empty(PatchData &patch,
									uint32_t set_id,
									std::optional<PatchLocHash> patch_loc_hash,
									bool is_patch_playing,
									PatchModQueue &patch_mod_queue,
									PageList &page_list) {
	if (!patch.remove_knobset_if_empty(set_id))
		return false;

	if (is_patch_playing)
		patch_mod_queue.put(RemoveKnobSetIfEmpty{.set_id = set_id});

	page_list.knobset_removed(patch_loc_hash, set_id, is_patch_playing);
	return true;
}

// Removes all empty knob sets (except the first one), e.g. after removing a module
inline void remove_empty_knobsets(PatchData &patch,
								  std::optional<PatchLocHash> patch_loc_hash,
								  bool is_patch_playing,
								  PatchModQueue &patch_mod_queue,
								  PageList &page_list) {
	// Go from highest to lowest so each removal only re-indexes knob sets we've already checked
	for (auto set_id = patch.knob_sets.size(); set_id > 1; set_id--) {
		remove_knobset_if_empty(patch, set_id - 1, patch_loc_hash, is_patch_playing, patch_mod_queue, page_list);
	}
}

} // namespace MetaModule
