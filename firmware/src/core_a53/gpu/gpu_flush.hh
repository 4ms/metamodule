#pragma once
#include "etna.hh"
#include "lvgl.h"
#include <cstdint>
#include <optional>

namespace MetaModule
{

// The GUI's flush on the GPU: LVGL renders (direct mode) into a full-screen RGB565 draw buffer, and the RS engine
// copies each flushed area into the ARGB8888 framebuffer, converting the format on the way (core_a53/lvgl_display.hh).
//
// The RS works in 4x4 pixel blocks, 16 pixels wide: each area is widened to that (the rest of the draw buffer is the
// screen as it is, in direct mode). The GUI's place in the framebuffer must be aligned to it too.
class GpuFlush {
public:
	// Checks the RS's conversion against the CPU's (lv_color_to32()) first: false (use the CPU) if it's not right
	bool init(const lv_color_t *draw_buffer, uint32_t view_width, uint32_t view_height, uint32_t *framebuffer,
			  uint32_t fb_width, uint32_t offset_x, uint32_t offset_y);

	// Copies the area (view coordinates) from the draw buffer to the framebuffer, and waits for it
	bool flush(const lv_area_t *area);

private:
	bool self_test();

	etna::Gpu *gpu_ = nullptr;
	etna::Bo draw_buf_{};
	etna::Bo fb_{};
	uint32_t view_w_ = 0, view_h_ = 0;
	uint32_t fb_w_ = 0, off_x_ = 0, off_y_ = 0;
	uint32_t flags_ = etna::BlitNone; // R<->B swap, if the self-test finds it's needed
	// One command stream, rewound for each flush (submit() copies it into the ring). The pool is a bump allocator:
	// a stream per flush would use it up.
	std::optional<etna::CmdStream> cs_;
};

} // namespace MetaModule
