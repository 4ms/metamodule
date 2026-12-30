#pragma once
#include "CoreModules/CoreProcessor.hh"
#include <memory>

namespace MetaModule::NanoVG
{

class PathRenderer;

// Alternative to CoreProcessor::show_graphic_display() that does not need a pixel buffer.
// The display's paths can be rasterized with the PathRenderer after calling draw_graphic_display().
// Call hide_graphic_display() when done, as usual.
//
// Returns nullptr if the module doesn't support this (it's not a rack::Module, or it draws its own pixels).
// In that case, use CoreProcessor::show_graphic_display() with a pixel buffer.
std::shared_ptr<PathRenderer> show_bufferless_graphic_display(
	CoreProcessor *module, int display_id, unsigned width, unsigned height, lv_obj_t *canvas);

} // namespace MetaModule::NanoVG
