#include "gpu_flush.hh"
#include "drivers/cache.hh"
#include "gpu.hh"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace MetaModule
{

namespace
{
uint32_t addr(const void *p) {
	return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
}
} // namespace

bool GpuFlush::init(const lv_color_t *draw_buffer,
					uint32_t view_width,
					uint32_t view_height,
					uint32_t *framebuffer,
					uint32_t fb_width,
					uint32_t offset_x,
					uint32_t offset_y) {
	gpu_ = gpu();
	if (!gpu_)
		return false;

	if ((view_width % 16) || (view_height % 4) || (offset_x % 16) || (offset_y % 4)) {
		printf("GpuFlush: the GUI's size and place must be aligned to 16x4 pixels\n");
		return false;
	}

	view_w_ = view_width;
	view_h_ = view_height;
	fb_w_ = fb_width;
	off_x_ = offset_x;
	off_y_ = offset_y;
	draw_buf_ = {.phys = addr(draw_buffer), .bytes = view_width * view_height * uint32_t(sizeof(lv_color_t))};
	fb_ = {.phys = addr(framebuffer), .bytes = fb_width * (offset_y + view_height) * 4};

	cs_.emplace(gpu_->new_cmd_stream(64));
	return self_test();
}

// Convert a 64x8 test pattern of every R, G and B level, both ways round, and compare with lv_color_to32() (which
// scales 5 and 6 bit channels to 8 bits): allow for the RS rounding differently
bool GpuFlush::self_test() {
	constexpr uint32_t W = 64, H = 8;
	auto src = gpu_->alloc(W * H * 2);
	auto dst = gpu_->alloc(W * H * 4);
	if (!src || !dst)
		return false;

	auto s = src.span<lv_color_t>();
	for (uint32_t i = 0; i < W * H; i++) {
		auto r = i % 32, g = (i / 2) % 64, b = 31 - (i % 32);
		s[i].full = uint16_t((r << 11) | (g << 5) | b);
	}
	src.cpu_fini(etna::RelocWrite);

	auto close = [](uint32_t a, uint32_t b) {
		for (unsigned sh = 0; sh < 24; sh += 8)
			if (std::abs(int((a >> sh) & 0xFF) - int((b >> sh) & 0xFF)) > 8)
				return false;
		return true;
	};

	for (uint32_t flags : {uint32_t(etna::BlitNone), uint32_t(etna::BlitSwapRB)}) {
		auto cs = gpu_->new_cmd_stream();
		etna::blit_rect(
			cs, dst, 0, W * 4, etna::Format::A8R8G8B8, src, 0, W * 2, etna::Format::R5G6B5, W, H, flags);
		if (!gpu_->submit_and_wait(cs)) {
			printf("GpuFlush: self-test blit FAILED\n");
			return false;
		}
		dst.cpu_prep(etna::RelocRead);
		auto d = dst.span<uint32_t>();

		uint32_t bad = 0;
		for (uint32_t i = 0; i < W * H; i++)
			bad += !close(d[i], lv_color_to32(s[i]));
		printf("GpuFlush: RS R5G6B5 -> A8R8G8B8%s: %u of %u pixels differ (e.g. %04x -> %08x, CPU %08x)\n",
			   flags ? " (R<->B swapped)" : "",
			   unsigned(bad),
			   unsigned(W * H),
			   unsigned(s[31].full),
			   unsigned(d[31]),
			   unsigned(lv_color_to32(s[31])));
		if (bad == 0) {
			flags_ = flags;
			return true;
		}
	}
	return false;
}

bool GpuFlush::flush(const lv_area_t *area) {
	// Widen to the RS's blocks: x to multiples of 16, y to multiples of 4
	uint32_t x1 = uint32_t(std::max<int32_t>(area->x1, 0)) & ~15u;
	uint32_t y1 = uint32_t(std::max<int32_t>(area->y1, 0)) & ~3u;
	uint32_t x2 = std::min<uint32_t>(uint32_t(area->x2) | 15u, view_w_ - 1);
	uint32_t y2 = std::min<uint32_t>(uint32_t(area->y2) | 3u, view_h_ - 1);
	uint32_t w = x2 - x1 + 1;
	uint32_t h = y2 - y1 + 1;

	// The CPU (LVGL) wrote those rows of the draw buffer: push them out to DDR
	auto src_offset = (y1 * view_w_ + x1) * 2;
	mdrivlib::SystemCache::clean_dcache_by_range(reinterpret_cast<void *>(draw_buf_.phys + y1 * view_w_ * 2),
												 h * view_w_ * 2);

	auto dst_offset = ((off_y_ + y1) * fb_w_ + off_x_ + x1) * 4;
	auto &cs = *cs_;
	cs.reset();
	etna::blit_rect(cs,
					fb_,
					dst_offset,
					fb_w_ * 4,
					etna::Format::A8R8G8B8,
					draw_buf_,
					src_offset,
					view_w_ * 2,
					etna::Format::R5G6B5,
					w,
					h,
					flags_);
	return gpu_->submit_and_wait(cs);
}

} // namespace MetaModule
