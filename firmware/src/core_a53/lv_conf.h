#pragma once

// LVGL config for prox (as MP2's): the MP1 config, so rendering matches, with overrides.
#include "../../lib/lvgl/lv_conf.h"

// FPS/CPU overlay during bring-up
#undef LV_USE_PERF_MONITOR
#define LV_USE_PERF_MONITOR 1
