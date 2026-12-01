#include <cstdint>
#include <cstdlib>

// prox version of src/hardware_support/random.cc
// FIXME: use the i.MX8MN's RNG (CAAM). Until then the "hardware" random numbers come from rand().

namespace MetaModule::System
{

bool hardware_random_ready() {
	return true;
}

uint32_t hardware_random() {
	return std::rand();
}

uint32_t random() {
	return std::rand();
}

} // namespace MetaModule::System
