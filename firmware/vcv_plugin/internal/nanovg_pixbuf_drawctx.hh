#pragma once

#include "lvgl.h"
#include "nanovg_path_renderer.hh"
#include <cstdio>
#include <memory>
#include <span>
#include <vector>

namespace MetaModule::NanoVG
{

struct Texture {
	std::vector<lv_color_t> pix;
	size_t w{};
	size_t h{};

	lv_color_t px(size_t x, size_t y) const {
		return pix[x + y * w];
	}

	lv_color_t &px(size_t x, size_t y) {
		return pix[x + y * w];
	}
	//type?
	//flags?
};

struct TextRenderCacheEntry {
	float x;
	float y;
	int align;
	lv_obj_t *label;
	uint32_t last_drawn_frame;

	bool operator==(const TextRenderCacheEntry &other) const {
		return x == other.x && y == other.y && align == other.align;
	}
};

struct DrawContext {
	lv_obj_t *canvas{};
	lv_draw_label_dsc_t label_dsc{};

	std::vector<Texture> textures;

	std::vector<TextRenderCacheEntry> labels;

	uint32_t draw_frame_ctr{};

	unsigned px_per_3U = 240;

	std::shared_ptr<PathRenderer> renderer;

	// If this is empty, then paths are rasterized later, by the renderer
	std::span<uint32_t> pix_buffer;

	DrawContext(lv_obj_t *canvas, unsigned width, unsigned height, unsigned px_per_3U, std::span<uint32_t> buff = {})
		: canvas{canvas}
		, px_per_3U{px_per_3U}
		, renderer{std::make_shared<PathRenderer>(width, height, px_per_3U)}
		, pix_buffer{buff} {

		lv_draw_label_dsc_init(&label_dsc);
	}
};

inline DrawContext *get_drawcontext(void *uptr) {
	return (DrawContext *)(uptr);
}

} // namespace MetaModule::NanoVG
