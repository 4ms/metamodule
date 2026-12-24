#include "nanovg_path_renderer.hh"
#include "CoreModules/elements/units.hh"
#include "gui/styles.hh"
#include "src/draw/sw/lv_draw_sw.h"
#include "thorvg.h"
#include <algorithm>
#include <array>

namespace MetaModule::NanoVG
{

namespace
{

// Rasterizing is done in bands of up to this many pixels.
// Smaller bands use less of the L2 cache, but every path is re-processed for each band it touches.
// The default matches LVGL's draw buffers (1/4 screen), so that normally there's one band per LVGL refresh area.
constexpr int MaxBandPixels = 320 * 240 / 4;

// Shared by all displays: only used within PathRenderer::draw(), which only the GUI thread calls
alignas(64) std::array<uint32_t, MaxBandPixels> band_buffer;

// Converts one row of pixels to LVGL's color + mask format, and blends it.
void blend_row(lv_draw_ctx_t *draw_ctx, std::span<const uint32_t> pixels, int x, int y, bool has_masks) {
	constexpr size_t ChunkSize = 320;
	std::array<lv_color_t, ChunkSize> colors;
	std::array<lv_opa_t, ChunkSize> opacity;

	while (!pixels.empty()) {
		auto chunk = pixels.first(std::min(pixels.size(), ChunkSize));

		uint32_t any_alpha = 0;
		for (auto i = 0u; auto pixel : chunk) {
			auto alpha = pixel >> 24;
			any_alpha |= alpha;
			// Note: color is pre-multiplied by alpha, and will be multiplied again when blending.
			colors[i].full = lv_color_make_rgb565(pixel >> 16, pixel >> 8, pixel).full;
			opacity[i] = alpha;
			i++;
		}

		if (any_alpha) {
			lv_draw_mask_res_t mask_res = LV_DRAW_MASK_RES_CHANGED;
			if (has_masks)
				mask_res = lv_draw_mask_apply(opacity.data(), x, y, chunk.size());

			if (mask_res != LV_DRAW_MASK_RES_TRANSP) {
				lv_area_t area{
					.x1 = (lv_coord_t)x,
					.y1 = (lv_coord_t)y,
					.x2 = (lv_coord_t)(x + chunk.size() - 1),
					.y2 = (lv_coord_t)y,
				};

				lv_draw_sw_blend_dsc_t dsc{};
				dsc.blend_area = &area;
				dsc.src_buf = colors.data();
				dsc.mask_buf = opacity.data();
				dsc.mask_area = &area;
				// Even if no masks changed anything, we still need the opacity to be used
				dsc.mask_res = LV_DRAW_MASK_RES_CHANGED;
				dsc.opa = LV_OPA_COVER;
				dsc.blend_mode = LV_BLEND_MODE_NORMAL;
				lv_draw_sw_blend(draw_ctx, &dsc);
			}
		}

		x += chunk.size();
		pixels = pixels.subspan(chunk.size());
	}
}

} // namespace

PathRenderer::PathRenderer(unsigned width, unsigned height, unsigned px_per_3U)
	: width(width)
	, height(height)
	, scaling(mm_to_px(to_mm(1.), px_per_3U))
	, tvg_canvas{tvg::SwCanvas::gen()} {
	// @pp3U=811 => scaling = 2.1
	// @pp3U=240 => scaling = 0.633
	// @pp3U=180 => scaling = 0.474
}

PathRenderer::~PathRenderer() {
	delete tvg_canvas;
}

void PathRenderer::attach(lv_obj_t *obj) {
	lv_obj_add_event_cb(obj, draw_event_cb, LV_EVENT_DRAW_MAIN, this);
}

void PathRenderer::detach(lv_obj_t *obj) {
	lv_obj_remove_event_cb_with_user_data(obj, draw_event_cb, this);
}

void PathRenderer::invalidate_changes(lv_obj_t *obj) const {
	auto changed = to_pixels(recorder.changed_bounds());
	if (changed.empty())
		return;

	lv_area_t area{
		.x1 = (lv_coord_t)(obj->coords.x1 + changed.x1),
		.y1 = (lv_coord_t)(obj->coords.y1 + changed.y1),
		.x2 = (lv_coord_t)(obj->coords.x1 + changed.x2),
		.y2 = (lv_coord_t)(obj->coords.y1 + changed.y2),
	};
	lv_obj_invalidate_area(obj, &area);
}

void PathRenderer::draw_event_cb(lv_event_t *event) {
	auto renderer = static_cast<PathRenderer *>(lv_event_get_user_data(event));
	auto draw_ctx = lv_event_get_draw_ctx(event);
	auto obj = lv_event_get_target(event);

	if (renderer && draw_ctx && obj)
		renderer->draw(draw_ctx, obj->coords);
}

void PathRenderer::draw(lv_draw_ctx_t *draw_ctx, lv_area_t const &obj_coords) {
	const PixelArea refresh_area{
		draw_ctx->clip_area->x1 - obj_coords.x1,
		draw_ctx->clip_area->y1 - obj_coords.y1,
		draw_ctx->clip_area->x2 - obj_coords.x1,
		draw_ctx->clip_area->y2 - obj_coords.y1,
	};

	// Limit to the area that has something drawn in it
	PixelArea area;
	for (auto const &path : recorder.get_paths()) {
		area = area.united(to_pixels(path.bounds).intersected(refresh_area));
	}
	if (area.empty())
		return;

	// Rows in the band buffer start from the left edge of the display: see rasterize()
	const auto stride = area.x2 + 1;
	const auto band_height = MaxBandPixels / stride;
	if (band_height == 0)
		return;

	const bool has_masks = lv_draw_mask_is_any(draw_ctx->clip_area);

	for (auto y = area.y1; y <= area.y2; y += band_height) {
		PixelArea band{area.x1, y, area.x2, std::min(y + band_height - 1, area.y2)};

		// ThorVG's anti-aliasing can differ in the first column of the viewport, so include an extra column on the left
		// which doesn't get blended
		rasterize(band_buffer, stride, {std::max(band.x1 - 1, 0), band.y1, band.x2, band.y2});

		for (auto row = 0; row < band.height(); row++) {
			blend_row(draw_ctx,
					  std::span{band_buffer}.subspan(row * stride + band.x1, band.width()),
					  obj_coords.x1 + band.x1,
					  obj_coords.y1 + band.y1 + row,
					  has_masks);
		}
	}
}

void PathRenderer::rasterize_all(std::span<uint32_t> pix_buffer) {
	if (pix_buffer.size() >= size_t(width * height))
		rasterize(pix_buffer, width, {0, 0, width - 1, height - 1});
}

void PathRenderer::rasterize(std::span<uint32_t> buffer, int stride, PixelArea const &area) {
	for (auto row = 0; row < area.height(); row++) {
		std::ranges::fill(buffer.subspan(row * stride + area.x1, area.width()), 0);
	}

	// Tell ThorVG the buffer starts at the top of the display, and then use the viewport to limit drawing to the
	// rows which really are in the buffer. If we translated the paths instead, then ThorVG would round their
	// coordinates differently for each area, and the edges of partially refreshed paths wouldn't quite match.
	auto top_of_display = reinterpret_cast<uintptr_t>(buffer.data()) - sizeof(uint32_t) * stride * area.y1;
	tvg_canvas->target(
		reinterpret_cast<uint32_t *>(top_of_display), stride, stride, area.y2 + 1, tvg::ColorSpace::ARGB8888);
	tvg_canvas->viewport(area.x1, area.y1, area.width(), area.height());

	for (auto const &path : recorder.get_paths()) {
		if (!to_pixels(path.bounds).intersected(area).empty())
			rasterize_path(path);
	}
}

void PathRenderer::rasterize_path(PathRecorder::Path const &path) {
	auto points = recorder.get_points(path);
	if (points.empty())
		return;

	auto poly = tvg::Shape::gen();

	poly->moveTo(points[0].x, points[0].y);
	for (auto pt : points.subspan(1)) {
		poly->lineTo(pt.x, pt.y);
	}

	auto [r, g, b, a] = path.rgba;

	if (path.type == PathRecorder::Path::Type::Fill) {
		poly->close();
		poly->fill(r, g, b, a);
	} else {
		poly->strokeFill(r, g, b, a);
		poly->strokeWidth(path.stroke_width);
	}

	// Clip/Scissor
	if (path.clip) {
		auto clip_region = tvg::Shape::gen();
		clip_region->appendRect(path.clip->x, path.clip->y, path.clip->w, path.clip->h);
		poly->clip(clip_region);
	}

	// Scene is required for clipping (at least in ThorVG 1.0-pre)
	auto scene = tvg::Scene::gen();
	scene->push(poly);
	scene->scale(scaling);

	tvg_canvas->push(scene);
	tvg_canvas->draw();
	tvg_canvas->sync();
	tvg_canvas->remove();
}

PixelArea PathRenderer::to_pixels(PathRecorder::Bounds const &bounds) const {
	return PixelArea::covering(bounds, scaling).intersected({0, 0, width - 1, height - 1});
}

} // namespace MetaModule::NanoVG
