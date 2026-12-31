#include "doctest.h"
#include "patch_play/live_load.hh"

using namespace MetaModule;

TEST_CASE("LiveLoadMeter: average over a window from two totals") {
	LiveLoadMeter meter;
	meter.set_detailed(true);
	constexpr uint32_t Period = 1000;
	constexpr unsigned NumModules = 3;

	// Before the window: module 1 at 50%, to show it does not leak into the average
	for (int i = 0; i < 10; i++) {
		meter.tally_module(1, 500);
		meter.tally_update_patch(500, 500, 0, 0, 0, 0);
		meter.finish_block(Period, Period, NumModules);
	}
	auto start = meter.totals();

	// The window: module 1 at 10% and 30% in turns, module 2 at 20%
	for (int i = 0; i < 100; i++) {
		meter.tally_module(1, (i % 2) ? 300 : 100);
		meter.tally_module(2, 200);
		meter.tally_update_patch(400, 400, 0, 0, 0, 0);
		meter.finish_block(Period, Period, NumModules);
	}
	auto end = meter.totals();

	auto avg = LiveLoadMeter::average(start, end, NumModules);
	CHECK(avg.valid);
	CHECK(avg.modules[1] == 200); // tenths of a percent: 20.0%
	CHECK(avg.modules[2] == 200);
	CHECK(avg.core_modules[0] == 400);

	SUBCASE("No block in between: not valid") {
		CHECK_FALSE(LiveLoadMeter::average(end, end, NumModules).valid);
	}
}
