#pragma once
#include "page_args.hh"
#include "patch/patch_data.hh"
#include "patch_file/patch_location.hh"
#include "util/circular_stack.hh"
#include <array>
#include <cstdint>
#include <optional>

namespace MetaModule
{

//forward declare
struct PageBase;

enum class PageId {
	MainMenu,
	PatchSel,
	PatchView,
	ModuleView,
	KnobSetView,
	KnobMap,
	SystemMenu,
	ModuleList,
	JackMapView,
	MidiMapView,
	FullscreenGraphic,
};

struct PageWithArgs {
	PageBase *page;
	PageArguments *args;
};

class PageList {
	bool _new_page_requested = false;

	static constexpr uint32_t MaxPages = 11;
	std::array<PageBase *, MaxPages> _pages{};

	uint32_t _active_knobset_id = 0;

	struct PageHistory {
		PageId page;
		PageArguments args;
	};
	CircularStack<PageHistory, 64> _page_history;

	PageHistory _current_state{};

public:
	void set_active_knobset(uint32_t id) {
		_active_knobset_id = id;
	}

	uint32_t get_active_knobset() {
		return _active_knobset_id;
	}

	// Call after a knob set was removed from a patch (higher knob sets shifted down).
	// Re-indexes the active knob set (if it's the playing patch) and the knob sets
	// referenced by the page history, so they still refer to the same knob sets.
	// References to the removed knob set now refer to the one before it.
	void knobset_removed(std::optional<PatchLocHash> patch_loc_hash, uint32_t removed_id, bool is_playing_patch) {
		if (is_playing_patch)
			_active_knobset_id = PatchData::knobset_id_after_removal(_active_knobset_id, removed_id);

		if (!patch_loc_hash.has_value())
			return;

		auto reindex = [&](PageHistory &state) {
			auto &args = state.args;
			if (args.patch_loc_hash == patch_loc_hash && args.view_knobset_id.has_value())
				args.view_knobset_id = PatchData::knobset_id_after_removal(*args.view_knobset_id, removed_id);
		};

		_page_history.for_each(reindex);
		reindex(_current_state);
	}

	// Associates a pointer to a Page with an id
	// Used only by request_new_page(PageId)
	bool register_page(PageBase *page, PageId id) {
		auto idx = static_cast<uint32_t>(id);
		if (idx >= MaxPages)
			return false;
		if (!page)
			return false;
		_pages[idx] = page;
		return true;
	}

	void request_initial_page(PageId pageid, PageArguments args) {
		_current_state = {pageid, args};
		_new_page_requested = true;
	}

	void update_state(PageId pageid, PageArguments args) {
		_current_state = {pageid, args};
	}

	void remove_history_matching_args(PageArguments args) {
		//TODO: could we remove the matching items?
		_page_history.clear();
		_page_history.push_back({.page = PageId::MainMenu});
	}

	// Go to a new page but don't push the current one into history
	void request_new_page_no_history(PageId pageid, PageArguments args) {
		// Requesting the same page that's most recent page in history
		// is just like going back, so pop
		auto last = _page_history.back();
		if (last.has_value() && last->page == pageid && last->args == args) {
			_page_history.pop_back();
		}

		_current_state = {pageid, args};
		_new_page_requested = true;
	}

	// Go to a new page and push the current one into history
	void request_new_page(PageId pageid, PageArguments args) {
		// Requesting the same page that's most recent page in history
		// is just like going back, so pop -- don't push
		auto last = _page_history.back();
		if (last.has_value() && last->page == pageid && last->args == args) {
			_page_history.pop_back();
		} else {
			_page_history.push_back(_current_state);
		}

		_current_state = {pageid, args};
		_new_page_requested = true;
	}

	// Requests to jump to the previous page in history
	// Returns false if history is empty
	bool request_last_page() {
		auto last = _page_history.pop_back();
		if (!last) {
			return false;
		}

		_current_state = last.value();
		_new_page_requested = true;
		return true;
	}

	// Returns the requested page, or else nullopt if no new page is requested
	std::optional<PageWithArgs> get_requested_page() {
		if (_new_page_requested) {
			_new_page_requested = false;
			return PageWithArgs{page(_current_state.page), &_current_state.args};

		} else
			return std::nullopt;
	}

	PageId current_page() const {
		return _current_state.page;
	}

	// Clears history and resets internal state
	void clear_history() {
		_page_history.clear();
		_new_page_requested = false;
	}

	PageBase *page(PageId id) {
		return _pages[static_cast<std::underlying_type_t<PageId>>(id)];
	}
};

} // namespace MetaModule
