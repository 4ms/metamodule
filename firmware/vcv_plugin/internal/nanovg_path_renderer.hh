#pragma once
#include "lvgl.h"
#include "nanovg_pixbuf_recorder.hh"
#include <cstdint>
#include <span>

namespace tvg
{
class SwCanvas;
}

namespace MetaModule::NanoVG
{

// Holds the paths that a graphic display drew in its last frame, and rasterizes them on demand.
//
// When attached to an LVGL object, paths are rasterized while LVGL refreshes that object, and only for the
// area being refreshed. So there's no need for a pixel buffer the size of the display.
//
// This is owned jointly by the NanoVG context (which the module owns) and the GUI object that attaches it,
// because either one might be destroyed first.
class PathRenderer {
public:
	PathRenderer(unsigned width, unsigned height, unsigned px_per_3U);
	~PathRenderer();

	PathRenderer(PathRenderer const &) = delete;
	PathRenderer &operator=(PathRenderer const &) = delete;

	// Draw into this between begin_frame() and commit_frame()
	PathRecorder recorder;

	void attach(lv_obj_t *obj);
	void detach(lv_obj_t *obj);

	// Invalidates the part of the object which the last committed frame changed
	void invalidate_changes(lv_obj_t *obj) const;

	// Rasterizes everything into a buffer that's the size of the display
	void rasterize_all(std::span<uint32_t> pix_buffer);

private:
	static void draw_event_cb(lv_event_t *event);

	void draw(lv_draw_ctx_t *draw_ctx, lv_area_t const &obj_coords);
	// Rasterizes an area of the display. The first row of the buffer is the top of the area,
	// and the first pixel of each row is the left edge of the display (not of the area).
	void rasterize(std::span<uint32_t> buffer, int stride, PixelArea const &area);
	void rasterize_path(PathRecorder::Path const &path);

	PixelArea to_pixels(PathRecorder::Bounds const &bounds) const;

	int width;
	int height;
	float scaling; // Ratio of 1 Rack pixel to 1 MM pixel
	tvg::SwCanvas *tvg_canvas{};
};

} // namespace MetaModule::NanoVG
