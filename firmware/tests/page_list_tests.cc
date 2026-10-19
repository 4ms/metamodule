#include "doctest.h"

#include "gui/pages/page_list.hh"

using namespace MetaModule;

namespace MetaModule
{
struct PageBase {
public:
	PageId id;
};
} // namespace MetaModule

TEST_CASE("typical use case") {

	PageBase pagea{PageId::PatchSel};
	PageBase pageb{PageId::PatchView};
	PageBase pagec{PageId::ModuleView};
	PageBase paged{PageId::SystemMenu};
	PageList page_list;

	page_list.register_page(&pagea, pagea.id);
	page_list.register_page(&pageb, pageb.id);
	page_list.register_page(&pagec, pagec.id);
	page_list.register_page(&paged, paged.id);

	// printf("a = %p\n", &pagea);
	// printf("b = %p\n", &pageb);
	// printf("c = %p\n", &pagec);
	// printf("d = %p\n", &paged);

	PageArguments args{};

	std::optional<PageWithArgs> pwa;

	// printf("start at page a\n");
	page_list.request_initial_page(pagea.id, args);

	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &pagea);

	// printf("page a gets a ui event, requests page b\n");
	page_list.request_new_page(pageb.id, args);
	//pageManager gets the page and jumps to it
	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &pageb);

	// printf("page b gets a ui event to go back (to pagea)\n");
	CHECK(page_list.request_last_page());
	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &pagea);

	// printf("page a gets a ui event to go to page c\n");
	page_list.request_new_page(pagec.id, args);
	//pageManager gets the page and jumps to it
	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &pagec);

	// printf("page c gets a ui event to go to page d\n");
	page_list.request_new_page(paged.id, args);
	//pageManager gets the page and jumps to it
	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &paged);

	// printf("page d gets a ui event to go back multiple times\n");
	// d -> c -> a -> stop
	CHECK(page_list.request_last_page());
	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &pagec);

	CHECK(page_list.request_last_page());
	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &pagea);

	CHECK_FALSE(page_list.request_last_page());
	pwa = page_list.get_requested_page();
	CHECK(!pwa.has_value());
}

TEST_CASE("request_new_page() without get_requested() will still add to the history") {
	PageList page_list;

	page_list.clear_history();

	PageBase pagea{PageId::PatchSel};
	PageBase pageb{PageId::PatchView};

	page_list.register_page(&pagea, pagea.id);
	page_list.register_page(&pageb, pageb.id);

	PageArguments args{};
	std::optional<PageWithArgs> pwa;

	page_list.request_new_page(pagea.id, args);
	//Oops! didn't actually jump to page a, since we didn't ever call get_requested_page()
	page_list.request_new_page(pageb.id, args);

	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &pageb);
	CHECK(page_list.request_last_page());

	//Here we see page a is still in the history
	//Bug? Should it be fixed? Doesn't matter?
	pwa = page_list.get_requested_page();
	CHECK(pwa);
	CHECK(pwa->page == &pagea);
}

TEST_CASE("Push arguments") {
	PageList page_list;
	page_list.clear_history();

	PageBase pagea{PageId::PatchSel};
	PageBase pageb{PageId::PatchView};
	PageBase pagec{PageId::ModuleView};
	PageBase paged{PageId::SystemMenu};

	page_list.register_page(&pagea, pagea.id);
	page_list.register_page(&pageb, pageb.id);
	page_list.register_page(&pagec, pagec.id);
	page_list.register_page(&paged, paged.id);

	std::optional<PageWithArgs> pwa;

	// Can use empty args
	page_list.request_new_page(pagea.id, {});
	pwa = page_list.get_requested_page();
	CHECK(pwa->args->patch_loc == std::nullopt);
	CHECK(pwa->args->module_id == std::nullopt);

	// Can set some args
	page_list.request_new_page(pagea.id, {.module_id = 2});
	pwa = page_list.get_requested_page();
	CHECK(pwa->args->patch_loc == std::nullopt);
	CHECK(pwa->args->module_id == 2);
	CHECK(pwa->args->mappedknob_id == std::nullopt);

	page_list.request_new_page(pagea.id, {.module_id = 3, .mappedknob_id = 5});
	pwa = page_list.get_requested_page();
	CHECK(pwa->args->patch_loc == std::nullopt);
	CHECK(pwa->args->module_id == 3);
	CHECK(pwa->args->mappedknob_id == 5);

	page_list.request_new_page(pagea.id, {.view_knobset_id = 9});
	pwa = page_list.get_requested_page();
	CHECK(pwa->args->patch_loc == std::nullopt);
	CHECK(pwa->args->module_id == std::nullopt);
	CHECK(pwa->args->mappedknob_id == std::nullopt);
	CHECK(pwa->args->view_knobset_id == 9);

	//History works
	page_list.request_last_page();
	pwa = page_list.get_requested_page();
	CHECK(pwa->args->patch_loc == std::nullopt);
	CHECK(pwa->args->module_id == 3);
	CHECK(pwa->args->mappedknob_id == 5);

	page_list.request_last_page();
	pwa = page_list.get_requested_page();
	CHECK(pwa->args->patch_loc == std::nullopt);
	CHECK(pwa->args->module_id == 2);
	CHECK(pwa->args->mappedknob_id == std::nullopt);

	page_list.request_last_page();
	pwa = page_list.get_requested_page();
	CHECK(pwa->args->patch_loc == std::nullopt);
	CHECK(pwa->args->module_id == std::nullopt);
}

TEST_CASE("Removing a knob set fixes the knob set ids in the history") {
	PageList page_list;

	PatchLocHash patch{"patch.yml", Volume::SDCard};
	PatchLocHash other_patch{"other.yml", Volume::SDCard};

	auto go_back = [&] {
		REQUIRE(page_list.request_last_page());
		return *page_list.get_requested_page()->args;
	};

	SUBCASE("Ids after the removed knob set move down, earlier ones stay") {
		page_list.request_initial_page(PageId::PatchView, {.patch_loc_hash = patch, .view_knobset_id = 0});
		page_list.request_new_page(PageId::KnobSetView, {.patch_loc_hash = patch, .view_knobset_id = 3});
		page_list.request_new_page(PageId::JackMapView, {.patch_loc_hash = patch, .view_knobset_id = 3});
		page_list.request_new_page(PageId::ModuleView, {.patch_loc_hash = patch, .view_knobset_id = 0});

		// Knob set 1 of 4 is removed
		page_list.remove_knobset_from_history(patch, 1, 3);

		CHECK(go_back().view_knobset_id == 2);
		CHECK(page_list.current_page() == PageId::JackMapView);

		CHECK(go_back().view_knobset_id == 2);
		CHECK(page_list.current_page() == PageId::KnobSetView);

		CHECK(go_back().view_knobset_id == 0);
		CHECK(page_list.current_page() == PageId::PatchView);

		CHECK_FALSE(page_list.request_last_page());
	}

	SUBCASE("Pages showing the removed knob set show the one that took its place") {
		page_list.request_initial_page(PageId::PatchView, {.patch_loc_hash = patch, .view_knobset_id = 1});
		page_list.request_new_page(PageId::KnobSetView, {.patch_loc_hash = patch, .view_knobset_id = 1});
		page_list.request_new_page(PageId::KnobMap, {.patch_loc_hash = patch, .view_knobset_id = 1});

		SUBCASE("Not the last knob set") {
			page_list.remove_knobset_from_history(patch, 1, 2);

			CHECK(go_back().view_knobset_id == 1);
			CHECK(page_list.current_page() == PageId::KnobSetView);
			CHECK(go_back().view_knobset_id == 1);
			CHECK(page_list.current_page() == PageId::PatchView);
		}

		SUBCASE("The last knob set") {
			page_list.remove_knobset_from_history(patch, 1, 1);

			CHECK(go_back().view_knobset_id == 0);
			CHECK(page_list.current_page() == PageId::KnobSetView);
			CHECK(go_back().view_knobset_id == 0);
			CHECK(page_list.current_page() == PageId::PatchView);
		}
	}

	SUBCASE("KnobMap pages for the removed knob set are dropped") {
		page_list.request_initial_page(PageId::PatchView, {.patch_loc_hash = patch});
		page_list.request_new_page(PageId::KnobSetView, {.patch_loc_hash = patch, .view_knobset_id = 1});
		page_list.request_new_page(PageId::KnobMap, {.patch_loc_hash = patch, .view_knobset_id = 1});
		page_list.request_new_page(PageId::ModuleView, {.patch_loc_hash = patch, .module_id = 2});
		page_list.request_new_page(PageId::KnobMap, {.patch_loc_hash = patch, .view_knobset_id = 2});
		page_list.request_new_page(PageId::ModuleView, {.patch_loc_hash = patch, .module_id = 3});

		page_list.remove_knobset_from_history(patch, 1, 2);

		// The KnobMap page for a later knob set is kept
		CHECK(go_back().view_knobset_id == 1);
		CHECK(page_list.current_page() == PageId::KnobMap);

		CHECK(go_back().module_id == 2);
		CHECK(page_list.current_page() == PageId::ModuleView);

		// The KnobMap page for knob set 1 is skipped
		CHECK(go_back().view_knobset_id == 1);
		CHECK(page_list.current_page() == PageId::KnobSetView);

		CHECK(go_back().view_knobset_id == std::nullopt);
		CHECK(page_list.current_page() == PageId::PatchView);
	}

	SUBCASE("MIDI maps and other patches are left alone") {
		page_list.request_initial_page(PageId::KnobSetView, {.patch_loc_hash = other_patch, .view_knobset_id = 2});
		page_list.request_new_page(PageId::KnobMap, {.patch_loc_hash = other_patch, .view_knobset_id = 0});
		page_list.request_new_page(PageId::MidiMapView, {.patch_loc_hash = patch});
		page_list.request_new_page(PageId::KnobMap, {.patch_loc_hash = patch, .view_knobset_id = PatchData::MIDIKnobSet});
		page_list.request_new_page(PageId::ModuleView, {.patch_loc_hash = patch});

		page_list.remove_knobset_from_history(patch, 0, 2);

		CHECK(go_back().view_knobset_id == PatchData::MIDIKnobSet);
		CHECK(page_list.current_page() == PageId::KnobMap);

		CHECK(go_back().view_knobset_id == std::nullopt);
		CHECK(page_list.current_page() == PageId::MidiMapView);

		CHECK(go_back().view_knobset_id == 0);
		CHECK(page_list.current_page() == PageId::KnobMap);

		CHECK(go_back().view_knobset_id == 2);
		CHECK(page_list.current_page() == PageId::KnobSetView);
	}
}

TEST_CASE("has_requested_page reports a pending request") {
	PageBase pagea{PageId::PatchSel};
	PageBase pageb{PageId::PatchView};
	PageList page_list;
	page_list.register_page(&pagea, pagea.id);
	page_list.register_page(&pageb, pageb.id);

	page_list.request_initial_page(pagea.id, {});
	CHECK(page_list.has_requested_page());
	page_list.get_requested_page();
	CHECK_FALSE(page_list.has_requested_page());

	page_list.request_new_page(pageb.id, {});
	CHECK(page_list.has_requested_page());
}

TEST_CASE("cancel_requested_page stays on the current page") {
	PageBase pagea{PageId::PatchSel};
	PageBase pageb{PageId::PatchView};
	PageBase pagec{PageId::FullscreenGraphic};
	PageList page_list;
	page_list.register_page(&pagea, pagea.id);
	page_list.register_page(&pageb, pageb.id);
	page_list.register_page(&pagec, pagec.id);

	page_list.request_initial_page(pagea.id, {});
	page_list.get_requested_page();
	page_list.request_new_page(pageb.id, {});
	page_list.get_requested_page();

	// Request c, but cancel it as it's about to be shown
	page_list.request_new_page(pagec.id, {.screensaver_mode = true});
	auto pwa = page_list.get_requested_page();
	REQUIRE(pwa);
	CHECK(pwa->page == &pagec);

	page_list.cancel_requested_page();
	CHECK(page_list.current_page() == PageId::PatchView);
	CHECK_FALSE(page_list.has_requested_page());

	// History is as it was before requesting c
	CHECK(page_list.request_last_page());
	pwa = page_list.get_requested_page();
	REQUIRE(pwa);
	CHECK(pwa->page == &pagea);
}

TEST_CASE("cancel_requested_page undoes a request that popped history") {
	PageBase pagea{PageId::PatchSel};
	PageBase pageb{PageId::PatchView};
	PageList page_list;
	page_list.register_page(&pagea, pagea.id);
	page_list.register_page(&pageb, pageb.id);

	page_list.request_initial_page(pagea.id, {});
	page_list.get_requested_page();
	page_list.request_new_page(pageb.id, {});
	page_list.get_requested_page();

	// Requesting the previous page pops it from history
	page_list.request_new_page(pagea.id, {});
	page_list.get_requested_page();

	page_list.cancel_requested_page();
	CHECK(page_list.current_page() == PageId::PatchView);

	CHECK(page_list.request_last_page());
	auto pwa = page_list.get_requested_page();
	REQUIRE(pwa);
	CHECK(pwa->page == &pagea);
}
