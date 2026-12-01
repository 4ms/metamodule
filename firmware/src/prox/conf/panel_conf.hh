#pragma once
#include "patch/panels/panel_pro_defs.hh"

using PanelDef = ProPanelDef;

namespace MetaModule
{

#ifdef PROX_EVK
// The EVK's PCM3168 module (on J1003): codec channel n is jack n, in and out (as imx8mn-player has it)
inline constexpr std::array<uint32_t, PanelDef::NumAudioIn> audio_in_order{0, 1, 2, 3, 4, 5};

constexpr bool codec_outs_match_panel_order = true;

constexpr unsigned panel_out_of_codec_chan(unsigned codec_chan) {
	return codec_chan;
}

#else
// The pro p1's jack board (as src/pro/conf/panel_conf.hh):

// The panel input jack (0 = In1) that each codec input channel reads.
// p1: codec input channels 1 and 2 read In2 and In1, and channels 3..6 read In3..In6 (verified on p1)
inline constexpr std::array<uint32_t, PanelDef::NumAudioIn> audio_in_order{1, 0, 2, 3, 4, 5};

constexpr bool codec_outs_match_panel_order = false;

// p1: the codec's output channels 1..8 drive Out8..Out1 (verified on p1)
constexpr unsigned panel_out_of_codec_chan(unsigned codec_chan) {
	return PanelDef::NumAudioOut - 1 - codec_chan;
}
#endif

} // namespace MetaModule
