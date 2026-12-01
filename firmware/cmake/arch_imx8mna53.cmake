# Arch flags for the i.MX8M Nano's Cortex-A53s (AArch64), for the prox build (cmake/imx8m.cmake)
# Execution model: non-secure EL1 under NXP's TF-A (matches mdrivlib target/imx8mn_ca53)

macro(set_arch_flags)
add_compile_definitions(
      IMX8MN
      CORE_CA53
      CPU_MIMX8MN6DVTJZ_ca53
)

# Note: MCU_FLAGS is used with linking as well
# Exceptions and RTTI are on, as on MP1's A7 and MP2's A35 (ryml reports parse errors by throwing, and the
# Rack adaptor uses dynamic_cast)
# The Cortex-A53 errata workarounds (835769, 843419) are on.
set(MCU_FLAGS
    -fno-math-errno
    -mcpu=cortex-a53
    -mlittle-endian
    -mfix-cortex-a53-835769
    -mfix-cortex-a53-843419
    -funsafe-math-optimizations
)

set(CMAKE_CXX_STANDARD 23)

add_compile_options(
  ${MCU_FLAGS}
  -nostdlib
  "$<$<CONFIG:Debug>:-O0>"
  "$<$<CONFIG:Debug>:-g3>"
  "$<$<CONFIG:Release>:-Ofast>"
  "$<$<CONFIG:RelWithDebInfo>:-Ofast>"
  "$<$<CONFIG:RelWithDebInfo>:-g3>"
  -fno-common
  -fdata-sections
  -ffunction-sections
  -nostartfiles
  -Wall
  -Werror=return-type
  -Wsign-compare
  -Wno-psabi
  "$<$<COMPILE_LANGUAGE:CXX>:-fno-threadsafe-statics>"
)

add_link_options(
  ${MCU_FLAGS}
  -Wl,--gc-sections
  -Wl,--fix-cortex-a53-843419
  -nostartfiles
)
endmacro()
