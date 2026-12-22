#pragma once
#include <cstdint>
#include <memory>
#include <span>

struct NVGcontext;

namespace MetaModule::NanoVG
{
class PathRenderer;
}

// Paths are rasterized into the pixel buffer each frame
NVGcontext *
nvgCreatePixelBufferContext(void *canvas, std::span<uint32_t> buffer, uint32_t buffer_width, uint32_t px_per_3U);

// Paths are only recorded. Use the PathRenderer to rasterize them.
NVGcontext *nvgCreateBufferlessContext(void *canvas, uint32_t width, uint32_t height, uint32_t px_per_3U);

std::shared_ptr<MetaModule::NanoVG::PathRenderer> nvgGetPathRenderer(NVGcontext *ctx);

// Deletes either type of context
void nvgDeletePixelBufferContext(NVGcontext *ctx);

// Call this before nvgBeginFrame(). Paths drawn after this are recorded, not rasterized.
void nvgBeginRecordedFrame(NVGcontext *ctx);

// Call this after nvgEndFrame(). Returns true if the recorded paths differ from the last frame's.
// If they do, and the context has a pixel buffer, then the buffer is cleared and the paths are rasterized into it.
bool nvgCommitRecordedFrame(NVGcontext *ctx);
