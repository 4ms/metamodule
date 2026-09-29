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

TEST_CASE("knobset_removed re-indexes the active knobset and page history") {
	PageBase patchview{PageId::PatchView};
	PageBase knobsetview{PageId::KnobSetView};
	PageBase knobmap{PageId::KnobMap};
	PageList page_list;
	page_list.register_page(&patchview, patchview.id);
	page_list.register_page(&knobsetview, knobsetview.id);
	page_list.register_page(&knobmap, knobmap.id);

	PatchLocHash this_patch{"this.yml", Volume::SDCard};
	PatchLocHash other_patch{"other.yml", Volume::SDCard};

	// Other patch -> this patch (knobset 3) -> knobset 1 -> knobset 2 -> KnobMap (knobset 2)
	page_list.request_initial_page(PageId::PatchView, {.patch_loc_hash = other_patch, .view_knobset_id = 3});
	page_list.request_new_page(PageId::PatchView, {.patch_loc_hash = this_patch, .view_knobset_id = 3});
	page_list.request_new_page(PageId::KnobSetView, {.patch_loc_hash = this_patch, .view_knobset_id = 1});
	page_list.request_new_page(PageId::KnobSetView, {.patch_loc_hash = this_patch, .view_knobset_id = 2});
	page_list.request_new_page(PageId::KnobMap, {.patch_loc_hash = this_patch, .view_knobset_id = 2});

	SUBCASE("Playing patch") {
		page_list.set_active_knobset(3);

		page_list.knobset_removed(this_patch, 2, true);

		// Active knobset was above the removed one, so it moves down
		CHECK(page_list.get_active_knobset() == 2);

		// Current page: was viewing the removed knobset, now views the one before it
		auto pwa = page_list.get_requested_page();
		REQUIRE(pwa);
		CHECK(pwa->args->view_knobset_id == 1);

		CHECK(page_list.request_last_page());
		pwa = page_list.get_requested_page();
		CHECK(pwa->page == &knobsetview);
		CHECK(pwa->args->view_knobset_id == 1);

		// Below the removed knobset: unchanged
		CHECK(page_list.request_last_page());
		pwa = page_list.get_requested_page();
		CHECK(pwa->page == &knobsetview);
		CHECK(pwa->args->view_knobset_id == 1);

		// Above the removed knobset: moves down
		CHECK(page_list.request_last_page());
		pwa = page_list.get_requested_page();
		CHECK(pwa->page == &patchview);
		CHECK(pwa->args->patch_loc_hash == this_patch);
		CHECK(pwa->args->view_knobset_id == 2);

		// Other patches are not touched
		CHECK(page_list.request_last_page());
		pwa = page_list.get_requested_page();
		CHECK(pwa->args->patch_loc_hash == other_patch);
		CHECK(pwa->args->view_knobset_id == 3);
	}

	SUBCASE("Active knobset below the removed one is unchanged") {
		page_list.set_active_knobset(1);
		page_list.knobset_removed(this_patch, 2, true);
		CHECK(page_list.get_active_knobset() == 1);
	}

	SUBCASE("Removing the active knobset activates the one before it") {
		page_list.set_active_knobset(2);
		page_list.knobset_removed(this_patch, 2, true);
		CHECK(page_list.get_active_knobset() == 1);
	}

	SUBCASE("Non-playing patch does not change the active knobset") {
		page_list.set_active_knobset(3);
		page_list.knobset_removed(this_patch, 2, false);
		CHECK(page_list.get_active_knobset() == 3);

		// ...but history is still re-indexed
		auto pwa = page_list.get_requested_page();
		REQUIRE(pwa);
		CHECK(pwa->args->view_knobset_id == 1);
	}

	SUBCASE("MIDI knobset id is not re-indexed") {
		page_list.request_new_page(PageId::KnobMap,
								   {.patch_loc_hash = this_patch, .view_knobset_id = PatchData::MIDIKnobSet});
		page_list.knobset_removed(this_patch, 1, true);
		auto pwa = page_list.get_requested_page();
		REQUIRE(pwa);
		CHECK(pwa->args->view_knobset_id == PatchData::MIDIKnobSet);
	}
}
