# Arch flags for the i.MX8M Nano's Cortex-M7 coprocessor, for the prox build. The M7 build is a separate CMake
# project (arm-none-eabi toolchain, src/core_m7); this file is included by it, not by the A53 build.
# Modeled on cmake/arch_mp25xm33.cmake.

macro(set_arch_flags)
add_compile_definitions(
    IMX8MN
    CORE_CM7
    ARM_MATH_CM7
    # The device headers: the new style (periph/) takes CPU_..._cm7, and fsl_device_registers.h (the older SDK's)
    # takes CPU_MIMX8MN6DVTJZ
    CPU_MIMX8MN6DVTJZ_cm7
    CPU_MIMX8MN6DVTJZ
)

# Note: MCU_FLAGS is used with linking as well. The i.MX8MN's M7 has a double-precision FPU.
set(MCU_FLAGS
    -mcpu=cortex-m7
    -mfpu=fpv5-d16
    -mthumb
    -mlittle-endian
    -mfloat-abi=hard
    -fno-exceptions
)

set(CMAKE_CXX_STANDARD 23)

add_compile_options(
  ${MCU_FLAGS}
  "$<$<CONFIG:Debug>:-O0>"
  "$<$<CONFIG:Debug>:-g3>"
  "$<$<CONFIG:Release>:-O3>"
  "$<$<CONFIG:RelWithDebInfo>:-O3>"
  "$<$<CONFIG:RelWithDebInfo>:-g3>"
  -fno-common
  -fdata-sections
  -ffunction-sections
  -nostartfiles
  -fno-unwind-tables
  -Wall
  -Werror=return-type
  -Wsign-compare
  -Wdouble-promotion
  $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
  $<$<COMPILE_LANGUAGE:CXX>:-fno-threadsafe-statics>
  $<$<COMPILE_LANGUAGE:CXX>:-Wno-psabi>
  $<$<COMPILE_LANGUAGE:CXX>:-Wno-register>
)

add_link_options(
    -Wl,--gc-sections
    -Wl,--no-warn-rwx-segments
    -nostartfiles
    ${MCU_FLAGS}
)
endmacro()
