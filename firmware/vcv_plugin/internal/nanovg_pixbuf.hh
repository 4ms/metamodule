#pragma once
#include <cstdint>
#include <span>

struct NVGcontext;

NVGcontext *
nvgCreatePixelBufferContext(void *canvas, std::span<uint32_t> buffer, uint32_t buffer_width, uint32_t px_per_3U);

void nvgDeletePixelBufferContext(NVGcontext *ctx);

// Call this before nvgBeginFrame(). Paths drawn after this are recorded, not rasterized.
void nvgBeginPixelBufferFrame(NVGcontext *ctx);

// Call this after nvgEndFrame(). If the recorded paths differ from the last frame's, then
// clears the pixel buffer, rasterizes the paths into it, and returns true.
// Otherwise returns false without touching the pixel buffer.
bool nvgRenderPixelBufferFrame(NVGcontext *ctx);
