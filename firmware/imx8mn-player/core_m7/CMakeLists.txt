# Cortex-M7 firmware for the i.MX8MN, bundled with the player (as MP2 bundles its M33 firmware: src/core_m33).
# Built as an ExternalProject of the player's CMakeLists.txt: it needs the arm-none-eabi toolchain, so it can't be
# a target of the player's (AArch64) project. The player embeds main_m7.bin (m7_firmware.S), and loads it to the
# M7's ITCM and starts it (m7.cc).
cmake_minimum_required(VERSION 3.22)

set(FWDIR ${CMAKE_CURRENT_LIST_DIR}/../..)

if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE ${FWDIR}/cmake/arm-none-eabi-gcc.cmake)
endif()

set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "")

project(imx8mn-m7 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(DEVICE ${FWDIR}/lib/cmsis-device/imx8mn6)

# The i.MX8MN's M7 has a double-precision FPU
set(MCU_FLAGS -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard)
add_compile_options(
  ${MCU_FLAGS}
  -O2
  -g
  -ffunction-sections
  -fdata-sections
  -Wall
  "$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti;-fno-threadsafe-statics>"
)
add_link_options(${MCU_FLAGS} -Wl,--gc-sections -Wl,--no-warn-rwx-segments --specs=nano.specs --specs=nosys.specs)

# NXP's startup (startup_MIMX8MN6_cm7.S) and SystemInit() (system_MIMX8MN6_cm7.c), unmodified
add_executable(main_m7.elf
  main.cc
  console.cc
  ${DEVICE}/Source/system_MIMX8MN6_cm7.c
  ${DEVICE}/Source/gcc/startup_MIMX8MN6_cm7.S
)
target_include_directories(main_m7.elf PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${DEVICE}/Include
  ${DEVICE}/Include/periph
  ${FWDIR}/lib/cmsis/Include
)
# The device headers: the new style (periph/) takes CPU_..._cm7, and fsl_device_registers.h (the older SDK's, which
# system_MIMX8MN6_cm7.c includes) takes CPU_MIMX8MN6DVTJZ
target_compile_definitions(main_m7.elf PRIVATE CPU_MIMX8MN6DVTJZ_cm7 CPU_MIMX8MN6DVTJZ)
target_link_options(main_m7.elf PRIVATE
  -T${CMAKE_CURRENT_LIST_DIR}/m7.ld
  -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/main_m7.map
)
set_target_properties(main_m7.elf PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/m7.ld)

add_custom_command(TARGET main_m7.elf POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:main_m7.elf> ${CMAKE_CURRENT_BINARY_DIR}/main_m7.bin
  COMMAND ${CMAKE_SIZE_UTIL} $<TARGET_FILE:main_m7.elf>
)
