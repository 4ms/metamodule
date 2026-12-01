// Functions in the plugin API (metamodule-plugin-sdk/api-symbols-mp2.txt) that the firmware has, but that the
// headless build the player is made from doesn't.
//
// The player links the real nanovg (CMakeLists.txt: plugins import it), which uses these, from the GUI's side
// (vcv_plugin/internal). The player has no GUI, so a module's graphic display is never shown: as the headless
// build's stubs (simulator/src/headless/nanovg.cc).
#include "vcv_plugin/internal/nanovg_pixbuf.hh"

#include "vcv_plugin/export/nanovg/fontstash-wrapper.h"

NVGcontext *nvgCreatePixelBufferContext(void *, std::span<uint32_t>, uint32_t, uint32_t) {
	return nullptr;
}

void nvgDeletePixelBufferContext(NVGcontext *) {
}

// Fonts (the GUI's are vcv_plugin/internal/fons-wrapper.cc, on its TTF fonts): no fonts. (The headless build's
// gui_stubs.cc has fonsCreateInternal() and fonsAddFont().)
int fonsAddFontMem(FONScontext *, const char *, unsigned char *, int, int, int) {
	return -1;
}
int fonsGetFontByName(FONScontext *, const char *) {
	return -1;
}
const char *fonsGetFontNameByHandle(FONScontext *, int) {
	return "";
}
void fonsDeleteInternal(FONScontext *) {
}
void fonsResetFallbackFont(FONScontext *, int) {
}
int fonsAddFallbackFont(FONScontext *, int, int) {
	return 0;
}
