#pragma once
#include "etna.hh"

namespace MetaModule
{
// prox's GPU (the GC7000UL, through lib/etna): brought up once, by core 1, which then owns it
bool init_gpu();
etna::Gpu *gpu(); // nullptr unless init_gpu() succeeded
} // namespace MetaModule
