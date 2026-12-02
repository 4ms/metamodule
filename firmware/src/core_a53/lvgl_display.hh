#pragma once
#include "conf/screen_buffer_conf.hh"
#if defined(PROX_GPU_GUI)
#include "gpu/gpu_flush.hh"
#endif
#include "drivers/cache.hh"
#include "drivers/system_reg.hh"
#include "gui/elements/screensaver.hh"
#include "lvgl.h"
#include "params/metaparams.hh"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <span>

namespace MetaModule
{

// LVGL display and input drivers for the DSI panel. prox's (the same as MP2's) version of MP1's MMDisplay + LVGLDriver
// (screen/lvgl_driver.hh).
//
// LVGL renders the GUI at viewWidth x viewHeight (MP1's 320x240) into a partial draw buffer.
// flush() rotates it into the framebuffer, which is in hardware orientation (720x1280
// portrait, ARGB8888). Then it cleans the framebuffer from the cache so the LTDC sees it.
//
// Input is an LVGL encoder fed from MetaParams (the rotary encoder and its button), as on MP1.
//
// TODO: this writes into the framebuffer the LTDC is scanning out, so fast animation can tear.
class LvglDisplay {
public:
	using HwPixel = uint32_t; // ARGB8888 (ScreenConf.pixel_format)

	static constexpr uint32_t HwWidth = ScreenBufferConf::width;
	static constexpr uint32_t HwHeight = ScreenBufferConf::height;
	static constexpr uint32_t ViewWidth = ScreenBufferConf::viewWidth;
	static constexpr uint32_t ViewHeight = ScreenBufferConf::viewHeight;
	static constexpr uint32_t OffsetX = ScreenBufferConf::viewOffsetX;
	static constexpr uint32_t OffsetY = ScreenBufferConf::viewOffsetY;
	static constexpr bool Rotated = ScreenBufferConf::rotation == ScreenBufferConf::CCW90;
	static_assert(Rotated || ScreenBufferConf::rotation == ScreenBufferConf::None,
				  "flush() only implements CCW90 and None");
	static_assert(Rotated ? (HwWidth == ScreenBufferConf::panelViewHeight && HwHeight == ScreenBufferConf::panelViewWidth) :
							(HwWidth == ScreenBufferConf::panelViewWidth && HwHeight == ScreenBufferConf::panelViewHeight));

	// With the GPU's flush (PROX_GPU_GUI, no rotation): LVGL's direct mode. The draw buffer is the whole GUI, at screen
	// coordinates, and the GPU copies each flushed area into the framebuffer (gpu/gpu_flush.hh).
	static constexpr bool DirectMode =
#if defined(PROX_GPU_GUI)
		!Rotated;
#else
		false;
#endif

	void init(std::span<HwPixel> framebuffer, std::span<lv_color_t> draw_buffer) {
		fb_ = framebuffer.data();
		draw_buf_pixels_ = draw_buffer.data();

		lv_init();
		lv_disp_draw_buf_init(&draw_buf_, draw_buffer.data(), nullptr, draw_buffer.size());
		lv_disp_drv_init(&disp_drv_);
		disp_drv_.draw_buf = &draw_buf_;
		disp_drv_.flush_cb = flush_cb;
		if constexpr (PrintStats)
			disp_drv_.monitor_cb = monitor_cb;
		disp_drv_.hor_res = ViewWidth;
		disp_drv_.ver_res = ViewHeight;
		disp_drv_.user_data = this;
		if constexpr (DirectMode) {
			disp_drv_.direct_mode = 1;
#if defined(PROX_GPU_GUI)
			gpu_flush_ok_ =
				gpu_flush_.init(draw_buffer.data(), ViewWidth, ViewHeight, fb_, HwWidth, OffsetX, OffsetY);
			printf("Display: flush on the %s\n", gpu_flush_ok_ ? "GPU" : "CPU (GPU flush not available)");
#endif
		}
		lv_disp_drv_register(&disp_drv_);

		lv_indev_drv_init(&indev_drv_);
		indev_drv_.type = LV_INDEV_TYPE_ENCODER;
		indev_drv_.read_cb = read_input_cb;
		indev_drv_.user_data = this;
		auto indev = lv_indev_drv_register(&indev_drv_);
		lv_indev_enable(indev, true);
		lv_indev_set_group(indev, nullptr);
	}

	// The input reads the encoder from these (owned by the Ui, which is created after LVGL is started)
	void connect_input(MetaParams &metaparams, Screensaver &screensaver) {
		metaparams_ = &metaparams;
		screensaver_ = &screensaver;
	}

private:
	HwPixel *fb_ = nullptr;
	lv_color_t *draw_buf_pixels_ = nullptr;
#if defined(PROX_GPU_GUI)
	GpuFlush gpu_flush_;
#endif
	bool gpu_flush_ok_ = false;
	MetaParams *metaparams_ = nullptr;
	Screensaver *screensaver_ = nullptr;
	lv_disp_draw_buf_t draw_buf_{};
	lv_disp_drv_t disp_drv_{};
	lv_indev_drv_t indev_drv_{};

	static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *pixels) {
		auto self = static_cast<LvglDisplay *>(drv->user_data);
		auto start = mdrivlib::read_cntpct();
		self->flush(area, pixels);
		self->stats.flush_ticks += mdrivlib::read_cntpct() - start;
		self->stats.flushes++;
		lv_disp_flush_ready(drv);
	}

	// Rendering statistics, printed every few seconds while the GUI draws (when measuring: set PrintStats): refreshes,
	// LVGL's time per refresh (render + flush), the flush's share, and the pixels drawn
	static constexpr bool PrintStats = false;
	struct Stats {
		uint32_t refreshes = 0;
		uint32_t refresh_ms = 0;
		uint32_t max_refresh_ms = 0;
		uint64_t pixels = 0;
		uint64_t flush_ticks = 0;
		uint32_t flushes = 0;
		uint64_t last_print = 0;
	} stats;
	static constexpr uint32_t StatsPeriodSec = 5;

	static void monitor_cb(lv_disp_drv_t *drv, uint32_t time_ms, uint32_t px) {
		auto &st = static_cast<LvglDisplay *>(drv->user_data)->stats;
		st.refreshes++;
		st.refresh_ms += time_ms;
		st.max_refresh_ms = std::max(st.max_refresh_ms, time_ms);
		st.pixels += px;

		auto now = mdrivlib::read_cntpct();
		auto freq = mdrivlib::read_cntfreq();
		if (now - st.last_print < StatsPeriodSec * freq)
			return;
		if (st.last_print) {
			auto secs = float(now - st.last_print) / float(freq);
			printf("GUI: %.1f refreshes/s, %u ms avg (max %u), flush %.2f ms avg (%u), %u kpx/refresh\n",
				   double(st.refreshes / secs),
				   unsigned(st.refresh_ms / st.refreshes),
				   unsigned(st.max_refresh_ms),
				   double(st.flushes ? float(st.flush_ticks) * 1000.f / float(freq) / float(st.refreshes) : 0.f),
				   unsigned(st.flushes),
				   unsigned(st.pixels / st.refreshes / 1000));
		}
		st = Stats{};
		st.last_print = now;
	}

	// Each view column vx is hardware line vx, so the inner loop writes one framebuffer line
	// sequentially (right to left) while reading a column of the draw buffer.
	// (Without rotation, e.g. prox on the EVK's HDMI monitor: line by line.)
	void flush(const lv_area_t *area, const lv_color_t *pixels) {
		const int32_t area_w = area->x2 - area->x1 + 1;

		if constexpr (DirectMode) {
			// LVGL's direct mode passes the whole screen as the area: what changed is the refresh's list of
			// invalidated areas (those not joined into others). Copy them once the last one is drawn.
			if (!lv_disp_flush_is_last(&disp_drv_))
				return;
			auto disp = _lv_refr_get_disp_refreshing();
			for (unsigned i = 0; i < disp->inv_p; i++) {
				if (!disp->inv_area_joined[i])
					flush_direct(&disp->inv_areas[i], pixels);
			}
			return;
		}

		if constexpr (!Rotated) {
			for (int32_t gy = area->y1; gy <= area->y2; gy++) {
				HwPixel *hw_line = &fb_[(OffsetY + gy) * HwWidth + OffsetX];
				const lv_color_t *src = &pixels[(gy - area->y1) * area_w];
				for (int32_t gx = area->x1; gx <= area->x2; gx++)
					hw_line[gx] = lv_color_to32(*src++);
			}
			auto first = &fb_[(OffsetY + area->y1) * HwWidth];
			auto lines = area->y2 - area->y1 + 1;
			mdrivlib::SystemCache::clean_dcache_by_range(first, lines * HwWidth * sizeof(HwPixel));
			return;
		}

		for (int32_t gx = area->x1; gx <= area->x2; gx++) {
			auto vx = OffsetX + gx;
			HwPixel *hw_line = &fb_[vx * HwWidth];
			const lv_color_t *src = &pixels[gx - area->x1];

			for (int32_t gy = area->y1; gy <= area->y2; gy++) {
				auto color = lv_color_to32(*src);
				auto vy = OffsetY + gy;
				hw_line[HwWidth - 1 - vy] = color;
				src += area_w;
			}
		}

		auto first_line = OffsetX + area->x1;
		mdrivlib::SystemCache::clean_dcache_by_range(&fb_[first_line * HwWidth], area_w * HwWidth * sizeof(HwPixel));
	}

	// Direct mode: copy an area of the draw buffer (the whole GUI, in view coordinates) to the framebuffer
	void flush_direct(const lv_area_t *area, const lv_color_t *pixels) {
#if defined(PROX_GPU_GUI)
		if (gpu_flush_ok_ && gpu_flush_.flush(area))
			return;
#endif
		for (int32_t gy = area->y1; gy <= area->y2; gy++) {
			HwPixel *hw_line = &fb_[(OffsetY + gy) * HwWidth + OffsetX];
			const lv_color_t *src = &pixels[gy * ViewWidth];
			for (int32_t gx = area->x1; gx <= area->x2; gx++)
				hw_line[gx] = lv_color_to32(src[gx]);
		}
		auto first = &fb_[(OffsetY + area->y1) * HwWidth];
		auto lines = area->y2 - area->y1 + 1;
		mdrivlib::SystemCache::clean_dcache_by_range(first, lines * HwWidth * sizeof(HwPixel));
	}

	static void read_input_cb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
		static_cast<LvglDisplay *>(drv->user_data)->read_input(data);
	}

	// Same as MP1's MMDisplay::read_input()
	void read_input(lv_indev_data_t *data) {
		auto m = metaparams_;
		data->continue_reading = false;

		if (!m || !screensaver_) {
			data->state = LV_INDEV_STATE_RELEASED;
			data->enc_diff = 0;
			return;
		}

		if (m->meta_buttons[0].is_pressed()) {
			if (m->rotary.motion != 0) {
				m->ignore_metabutton_release = true;
				m->rotary_with_metabutton.transfer_motion(m->rotary);
			}
		}

		data->state = m->rotary_button.is_pressed() ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
		data->enc_diff = m->rotary.use_motion();

		// Wake screensaver on any motion, clearing events from the GUI
		if (screensaver_->is_active()) {
			if (m->rotary_button.is_just_released() || data->enc_diff || m->meta_buttons[0].is_just_released()) {
				screensaver_->wake();
			}
			m->meta_buttons[0].clear_events();
			m->rotary_button.clear_events();
			data->enc_diff = 0;
			data->state = LV_INDEV_STATE_RELEASED;
		}
	}
};

} // namespace MetaModule
