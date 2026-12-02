#include "gpu.hh"

namespace MetaModule
{

namespace
{
etna::Gpu the_gpu;
bool gpu_ok = false;
} // namespace

bool init_gpu() {
	if (!gpu_ok)
		gpu_ok = the_gpu.init();
	return gpu_ok;
}

etna::Gpu *gpu() {
	return gpu_ok ? &the_gpu : nullptr;
}

} // namespace MetaModule
