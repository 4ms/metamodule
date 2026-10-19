#pragma once
#include "page_args.hh"
#include "patch_file/patch_location.hh"
#include "patch_play/knobset_removal.hh"
#include "util/circular_stack.hh"
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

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

	// How to undo the last request_new_page(), until the page is shown
	struct RequestUndo {
		enum class Action { None, Pushed, Popped } action = Action::None;
		PageHistory prev_state{};
		PageHistory popped{};
	} _undo{};

public:
	void set_active_knobset(uint32_t id) {
		_active_knobset_id = id;
	}

	uint32_t get_active_knobset() {
		return _active_knobset_id;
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
		_undo.action = RequestUndo::Action::None;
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

	// Fixes the knob set ids in the history after a knob set is removed from a patch.
	// Ids after the removed one move down by one. Pages that referred to the removed
	// knob set refer to the one that took its place, except for KnobMap pages:
	// those are dropped because their mapping no longer exists.
	void remove_knobset_from_history(PatchLocHash patch_loc_hash, uint32_t removed_id, uint32_t num_remaining) {
		std::vector<PageHistory> kept;
		kept.reserve(_page_history.size());

		while (auto item = _page_history.pop_back()) {
			auto &args = item->args;

			// Ids past the end are not knob sets in the patch (e.g. PatchData::MIDIKnobSet)
			bool is_knobset_in_patch = args.view_knobset_id && *args.view_knobset_id <= num_remaining &&
									   (!args.patch_loc_hash || *args.patch_loc_hash == patch_loc_hash);

			if (is_knobset_in_patch) {
				if (item->page == PageId::KnobMap && *args.view_knobset_id == removed_id)
					continue;

				args.view_knobset_id = knobset_idx_after_removal(*args.view_knobset_id, removed_id, num_remaining);
			}

			kept.push_back(*item);
		}

		for (auto it = kept.rbegin(); it != kept.rend(); ++it)
			_page_history.push_back(*it);
	}

	// Go to a new page but don't push the current one into history
	void request_new_page_no_history(PageId pageid, PageArguments args) {
		_undo.action = RequestUndo::Action::None;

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
		_undo.prev_state = _current_state;

		auto last = _page_history.back();
		if (last.has_value() && last->page == pageid && last->args == args) {
			_page_history.pop_back();
			_undo.action = RequestUndo::Action::Popped;
			_undo.popped = *last;
		} else {
			_page_history.push_back(_current_state);
			_undo.action = RequestUndo::Action::Pushed;
		}

		_current_state = {pageid, args};
		_new_page_requested = true;
	}

	// Undo the last request_new_page() (even if get_requested_page() returned it), as long
	// as the page wasn't shown. The current page and history are as they were before it.
	void cancel_requested_page() {
		using enum RequestUndo::Action;
		if (_undo.action == None)
			return;

		if (_undo.action == Pushed)
			_page_history.pop_back();
		else
			_page_history.push_back(_undo.popped);

		_current_state = _undo.prev_state;
		_new_page_requested = false;
		_undo.action = None;
	}

	bool has_requested_page() const {
		return _new_page_requested;
	}

	// Requests to jump to the previous page in history
	// Returns false if history is empty
	bool request_last_page() {
		_undo.action = RequestUndo::Action::None;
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
