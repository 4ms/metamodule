# Bare-metal headless patch player for the i.MX8MN A53s (8MNANOLPD4-EVK). Standalone project:
#   cmake -B build -G Ninja
#   cmake --build build
# Output: build/imx8mn-player.bin, linked to run at 0x40480000 (load it like imx8mn-bringup).
#
# The engine side is built the way simulator/CMakeLists.txt builds the headless simulator (same
# libraries, include paths and definitions), so the numbers compare with the headless simulator's
# under Linux. The hardware side uses mdrivlib's imx8mn_ca53 target, as imx8mn-bringup does.
cmake_minimum_required(VERSION 3.24)

if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/../cmake/aarch64-none-elf-gcc.cmake)
endif()

project(imx8mn-player LANGUAGES C CXX ASM)

if(POLICY CMP0156)
  cmake_policy(SET CMP0156 NEW)
endif()

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(FWDIR ${CMAKE_CURRENT_LIST_DIR}/..)
set(SIMDIR ${FWDIR}/../simulator)
set(LIBDIR ${FWDIR}/lib)
set(MDRIVLIB ${LIBDIR}/mdrivlib)
set(TARGET_DIR ${MDRIVLIB}/target/imx8mn_ca53)
set(MCUX ${LIBDIR}/mcux-drivers)

set(TFTP_DIR "" CACHE PATH "Copy imx8mn-player.bin here after each build (e.g. /private/tftpboot)")
set(RUN_SECONDS 10 CACHE STRING "Seconds of audio (at 48kHz) to process in each run")
set(LIVE_SECONDS 10 CACHE STRING "Live mode (with the codec board): seconds to play each patch")
set(PLAYER_PATCHES
    "Djembe4verb;Braids-Quad;EnOscPoly4;Befaco4msPlayground"
    CACHE STRING "Patches (patches/default/<name>.yml) to build in, for when the SD card has none. The first four also run on cores 0-3 at once")

# Same code paths as the headless simulator (e.g. CoreModules/4ms checks SIMULATOR)
set(SIMULATOR 1)
set(METAMODULE_HEADLESS 1)
# The headless preset simulates MP1 (its default METAMODULE_PLATFORM), so use the same panel
set(PANEL_DIR ${FWDIR}/src/medium)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Cortex-A53, with the errata workarounds. -Ofast = the headless build's -O3 -ffast-math.
# Exceptions and RTTI stay on (ryml throws; the Rack adaptor uses dynamic_cast), as in the firmware.
set(MCU_FLAGS -mcpu=cortex-a53 -mlittle-endian -mfix-cortex-a53-835769 -mfix-cortex-a53-843419)
add_compile_options(
  ${MCU_FLAGS}
  -Ofast
  -funsafe-math-optimizations
  -g
  -fno-common
  -ffunction-sections
  -fdata-sections
  -Wno-psabi
  "$<$<COMPILE_LANGUAGE:CXX>:-fno-threadsafe-statics>"
)
add_link_options(${MCU_FLAGS} -nostartfiles -Wl,--gc-sections -Wl,--fix-cortex-a53-843419)

set(LOG_LEVEL WARN CACHE STRING "Console log level")
include(${FWDIR}/cmake/log_levels.cmake)
enable_logging()

#
# The engine's libraries, as for the headless simulator
#
add_subdirectory(${LIBDIR}/cpputil cpputil)
target_compile_definitions(cpputil PUBLIC CPPUTIL_STATIC_STRING_USE_STD_STRING)

add_subdirectory(${LIBDIR}/thorvg thorvg)
add_subdirectory(${LIBDIR}/patch-serial patch-serial)

add_subdirectory(${FWDIR}/vcv_plugin vcv_plugin)
# References what plugins may use but the player doesn't, so it's linked in (as MP1 and MP2 do)
target_sources(vcv_plugin_export PRIVATE ${FWDIR}/vcv_plugin/export/src/keep-symbols.cc)
# (keep-symbols.cc: AArch64, so no MP1 exidx lookup to keep)
target_compile_definitions(vcv_plugin_export PRIVATE CORE_CA53)
# nanovg, which plugins use (the headless build has a partial stub instead): as vcv_plugin/export/CMakeLists.txt
# adds it when not headless
add_subdirectory(${FWDIR}/vcv_plugin/export/nanovg nanovg)
target_include_directories(nanovg PRIVATE ${FWDIR}/src)
target_link_libraries(nanovg PRIVATE metamodule::rack-interface)
target_link_libraries(vcv_plugin_export PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,nanovg>")
target_include_directories(vcv_plugin_internal BEFORE PRIVATE ${PANEL_DIR})
target_include_directories(vcv_plugin_export PRIVATE ${PANEL_DIR})

add_subdirectory(${FWDIR}/vcv_ports vcv_ports)
target_compile_options(vcv_ports INTERFACE -Wno-double-promotion)

set(CMSISCORE ${LIBDIR}/cmsis)
add_subdirectory(${LIBDIR}/cmsis-dsp cmsis-dsp)

add_subdirectory(${FWDIR}/coreproc_plugin coreproc_plugin)
add_subdirectory(${LIBDIR}/CoreModules CoreModules)
add_subdirectory(${LIBDIR}/CoreModules/4ms CoreModules-4ms)
target_compile_options(CoreModules INTERFACE -Wno-double-promotion)
target_link_libraries(CoreModules-4ms PUBLIC coreproc_plugin_export)

#
# The Cortex-M7 firmware (core_m7): a separate project (arm-none-eabi toolchain), embedded in the images, as MP2
# embeds its M33 firmware (cmake/mp2.cmake). m7.cc loads and starts it.
#
include(ExternalProject)
ExternalProject_Add(
  core_m7
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/core_m7
  BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/core_m7
  INSTALL_COMMAND ""
  BUILD_ALWAYS ON
  BUILD_BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/core_m7/main_m7.bin
)
set(M7_BIN ${CMAKE_CURRENT_BINARY_DIR}/core_m7/main_m7.bin)

#
# Hardware side: startup, MMU, GIC, cores, clocks, console and C runtime (mdrivlib + MCUX)
#
add_library(platform OBJECT
  platform.cc
  platform_audio.cc
  m7.cc
  m7_firmware.S
  system.cc
  ${FWDIR}/system/eh_frame_aarch64.cc
  ${FWDIR}/imx8mn-bringup/mmu.cc
  ${TARGET_DIR}/boot/startup_ca53.s
  ${TARGET_DIR}/boot/aux_core_startup.s
  ${TARGET_DIR}/boot/el2.S
  ${TARGET_DIR}/boot/vectors.S
  ${TARGET_DIR}/boot/irq_init.c
  ${TARGET_DIR}/boot/esr_decode.cc
  ${TARGET_DIR}/drivers/interrupt_handler.cc
  ${TARGET_DIR}/drivers/hal_cnt.cc
  ${TARGET_DIR}/drivers/cycle_counter.cc
  ${MCUX}/common/fsl_common.c
  ${MCUX}/common/fsl_common_arm.c
  ${MCUX}/imx8mn6/fsl_clock.c
  ${MCUX}/ii2c/fsl_i2c.c
  ${MCUX}/usdhc/fsl_usdhc.c
  ${MCUX}/sdma/fsl_sdma.c
)
target_include_directories(platform PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${TARGET_DIR}
  ${MDRIVLIB}/target/imx8mn
  ${MDRIVLIB}
  ${LIBDIR}/cpputil
  ${LIBDIR}/cmsis/Core_AArch64/Include
  ${LIBDIR}/cmsis-device/imx8mn6/Include
  ${MCUX}/common
  ${MCUX}/imx8mn6
  ${MCUX}/ii2c
  ${MCUX}/usdhc
  ${MCUX}/sdma
)
# SDMA registers take 32-bit addresses: the driver casts pointers (all below 4GB here) to uint32_t
set_source_files_properties(${MCUX}/sdma/fsl_sdma.c PROPERTIES COMPILE_OPTIONS -Wno-pointer-to-int-cast)
target_compile_definitions(platform PRIVATE IMX8MN CORE_CA53 CPU_MIMX8MN6DVTJZ_ca53 I2C_RETRY_TIMES=100000U)
target_compile_options(platform PRIVATE -O2)
add_dependencies(platform core_m7)
set_source_files_properties(m7_firmware.S PROPERTIES COMPILE_DEFINITIONS "M7_FIRMWARE_BIN=\"${M7_BIN}\""
                                                     OBJECT_DEPENDS ${M7_BIN})

# FatFS, on the SD card through the firmware's DiskOps (src/fs/fatfs): for the players (patches on the SD card)
# and imx8mn-sdtest
add_library(fatfs OBJECT
  ${FWDIR}/src/fs/fatfs/diskio.cc
  ${LIBDIR}/fatfs/source/ff.c
  ${LIBDIR}/fatfs/source/ffunicode.c
)
target_include_directories(fatfs PRIVATE ${FWDIR}/src/fs/fatfs ${LIBDIR}/fatfs/source)
target_compile_options(fatfs PRIVATE -O2)

#
# The patches, built into the image
#
set(PATCH_INCBINS "")
set(PATCH_NAMES "")
set(PATCH_TABLE "")
set(PATCH_FILES "")
set(i 0)
foreach(patch ${PLAYER_PATCHES})
  set(file ${FWDIR}/../patches/default/${patch}.yml)
  if(NOT EXISTS ${file})
    message(FATAL_ERROR "No patch file ${file}")
  endif()
  list(APPEND PATCH_FILES ${file})
  string(APPEND PATCH_INCBINS "patch_${i}_start:\n    .incbin \"${file}\"\npatch_${i}_end:\n")
  string(APPEND PATCH_NAMES "patch_${i}_name:\n    .asciz \"${patch}\"\n")
  string(APPEND PATCH_TABLE "    .quad patch_${i}_name, patch_${i}_start, patch_${i}_end\n")
  math(EXPR i "${i} + 1")
endforeach()
set(PATCH_COUNT ${i})
configure_file(patches.S.in ${CMAKE_CURRENT_BINARY_DIR}/patches.S @ONLY)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/patches.S PROPERTIES OBJECT_DEPENDS "${PATCH_FILES}")

#
# Engine side: the player, as the headless simulator builds main-headless.cc.
#
# One image per core count (PLAYER_CORE_COUNTS): imx8mn-player-<n>core.bin plays each patch split across
# n cores. The engine's core count is compile-time (mdrivlib's SMPControl::NumCores), so each image
# compiles the engine's own sources (the libraries are shared).
#
set(METAMODULE_FW_DIR ${FWDIR})
include(${FWDIR}/src/shared_sources.cmake)
include(${FWDIR}/vcv_ports/brands.cmake)

set(PLAYER_CORE_COUNTS "1;2;3;4" CACHE STRING "Build a player image for each of these core counts")

# mode: "sgi" (aux cores take an SGI for each command, as MP1/MP2 do) or "poll" (they poll for commands)
function(add_player num_cores mode)
  if(mode STREQUAL "poll")
    set(target imx8mn-player-${num_cores}core-poll)
  else()
    set(target imx8mn-player-${num_cores}core)
  endif()

  add_executable(${target}
    player.cc
    sd_card.cc
    sd_patches.cc
    plugins.cc
    plugin_host.cc
    # The plugin loader: the firmware's, as MP2 builds it
    ${FWDIR}/src/dynload/dynloader.cc
    ${FWDIR}/src/dynload/exidx_registry_aarch64.cc
    ${FWDIR}/src/fs/asset_drive/untar.cc
    ${CMAKE_CURRENT_BINARY_DIR}/patches.S
    ${FWDIR}/src/core_a35/async_thread_control.cc
    ${FWDIR}/src/hardware_support/filesystem_helpers.cc
    ${SIMDIR}/src/headless/gui_stubs.cc
    ${SIMDIR}/stubs/svg.cc
    ${FWDIR}/src/gui/pages/module_view/element_layout.cc
    ${MM_SHARED_CORE_SOURCES}
    $<TARGET_OBJECTS:platform>
    $<TARGET_OBJECTS:fatfs>
  )

  # engine_include/ first: its drivers/smp.hh, drivers/cycle_counter.hh and drivers/cache.hh are mdrivlib's, in
  # place of the simulator's stubs. mdrivlib and the device headers come last, for what those include.
  target_include_directories(${target} PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/engine_include
    ${CMAKE_CURRENT_LIST_DIR}
    ${SIMDIR}/src/headless
    ${SIMDIR}/src
    ${SIMDIR}/stubs
    ${PANEL_DIR}
    ${FWDIR}/src
    ${FWDIR}/src/console
    ${FWDIR}
    ${SIMDIR}
    ${TARGET_DIR}
    ${MDRIVLIB}/target/imx8mn
    ${MDRIVLIB}
    ${LIBDIR}/cmsis/Core_AArch64/Include
    ${LIBDIR}/cmsis-device/imx8mn6/Include
    # The SD card (patches on it): FatFS, and mdrivlib's uSDHC driver
    ${FWDIR}/src/fs/fatfs
    ${LIBDIR}/fatfs/source
    ${MCUX}/common
    ${MCUX}/imx8mn6
    ${MCUX}/usdhc
  )

  target_compile_definitions(${target} PRIVATE
    SIMULATOR
    METAMODULE
    RUN_SECONDS=${RUN_SECONDS}
    LIVE_SECONDS=${LIVE_SECONDS}
    IMX8MN
    CORE_CA53
    CPU_MIMX8MN6DVTJZ_ca53
    MDRIVLIB_SMP_NUM_CORES=${num_cores}
    $<$<STREQUAL:${mode},poll>:MDRIVLIB_SMP_POLL>
    METAMODULE_ELF64 # plugins are AArch64 ELFs (MP2's)
  )
  target_compile_options(${target} PRIVATE -Wall -Wno-double-promotion)

  foreach(brand ${brands})
    if(DEFINED OMIT_BRAND_${brand})
      target_compile_definitions(${target} PRIVATE -DOMIT_BRAND_${brand})
    else()
      target_compile_definitions(${target} PRIVATE -DBUILD_INTERNAL_${brand})
    endif()
  endforeach()

  target_link_libraries(${target} PRIVATE metamodule::patch-serial vcv_ports)
  target_link_libraries(${target} PUBLIC "$<LINK_LIBRARY:WHOLE_ARCHIVE,CoreModules-4ms>")
  target_link_libraries(${target} PUBLIC "$<LINK_LIBRARY:WHOLE_ARCHIVE,vcv_plugin_internal>")
  target_link_libraries(${target} PUBLIC "$<LINK_LIBRARY:WHOLE_ARCHIVE,vcv_plugin_export>")

  target_link_options(${target} PRIVATE
    -T${CMAKE_CURRENT_LIST_DIR}/linker.ld
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/${target}.map
    -Wl,--no-warn-rwx-segments
    --specs=nosys.specs
  )
  set_target_properties(${target} PROPERTIES SUFFIX ".elf" LINK_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/linker.ld)

  # The symbols plugins can use: the table of their addresses goes in the .symlist section, as on MP2
  # (cmake/mp2.cmake, with the same scripts). Their names are in the SDK (api-symbols-mp2.txt).
  set(symlist ${CMAKE_CURRENT_BINARY_DIR}/${target}-symlist.yaml)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND python3 ${FWDIR}/flashing/find_syms.py --symbols ${FWDIR}/metamodule-plugin-sdk/api-symbols-mp2.txt
            --elf $<TARGET_FILE:${target}> --out ${symlist}
    COMMAND python3 ${FWDIR}/flashing/zero-term.py --in ${symlist} --out ${symlist}
            --pad-to-section $<TARGET_FILE:${target}> .symlist
    COMMAND ${CMAKE_OBJCOPY} --update-section .symlist=${symlist} $<TARGET_FILE:${target}>
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${target}> ${CMAKE_CURRENT_BINARY_DIR}/${target}.bin
    COMMAND ${CMAKE_SIZE_UTIL} $<TARGET_FILE:${target}>
  )
  if(TFTP_DIR)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/${target}.bin ${TFTP_DIR}/${target}.bin
    )
  endif()
endfunction()

set(PLAYER_POLL_CORE_COUNTS "2;3;4" CACHE STRING "Also build a polling player image for each of these core counts")

foreach(n ${PLAYER_CORE_COUNTS})
  add_player(${n} sgi)
endforeach()
foreach(n ${PLAYER_POLL_CORE_COUNTS})
  add_player(${n} poll)
endforeach()

#
# SD card test (sdtest.cc): the uSDHC driver, and FatFS on it through the firmware's SDCardOps
#
option(SDTEST_WRITE "imx8mn-sdtest also writes (then deletes) a file, 1:/sdtest.bin" OFF)

add_executable(imx8mn-sdtest
  sdtest.cc
  $<TARGET_OBJECTS:fatfs>
  $<TARGET_OBJECTS:platform>
)
# engine_include/ for conf/sdcard_conf.hh (the EVK's slot); src/fs/fatfs for ffconf.h
target_include_directories(imx8mn-sdtest PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/engine_include
  ${CMAKE_CURRENT_LIST_DIR}
  ${FWDIR}/src
  ${FWDIR}/src/fs/fatfs
  ${LIBDIR}/fatfs/source
  ${TARGET_DIR}
  ${MDRIVLIB}/target/imx8mn
  ${MDRIVLIB}
  ${LIBDIR}/cmsis/Core_AArch64/Include
  ${LIBDIR}/cmsis-device/imx8mn6/Include
  ${MCUX}/common
  ${MCUX}/imx8mn6
  ${MCUX}/usdhc
)
target_compile_definitions(imx8mn-sdtest PRIVATE IMX8MN CORE_CA53 CPU_MIMX8MN6DVTJZ_ca53 $<$<BOOL:${SDTEST_WRITE}>:SDTEST_WRITE>)
target_compile_options(imx8mn-sdtest PRIVATE -O2 -Wall)
target_link_options(imx8mn-sdtest PRIVATE
  -T${CMAKE_CURRENT_LIST_DIR}/linker.ld
  -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/imx8mn-sdtest.map
  -Wl,--no-warn-rwx-segments
  --specs=nosys.specs
)
set_target_properties(imx8mn-sdtest PROPERTIES SUFFIX ".elf" LINK_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/linker.ld)
add_custom_command(TARGET imx8mn-sdtest POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:imx8mn-sdtest> ${CMAKE_CURRENT_BINARY_DIR}/imx8mn-sdtest.bin
  COMMAND ${CMAKE_SIZE_UTIL} $<TARGET_FILE:imx8mn-sdtest>
)
if(TFTP_DIR)
  add_custom_command(TARGET imx8mn-sdtest POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/imx8mn-sdtest.bin ${TFTP_DIR}/imx8mn-sdtest.bin
  )
endif()

#
# Audio test (audiotest.cc): SAI5 TDM + SDMA, with a PCM3168 codec board on J1003
#
add_executable(imx8mn-audiotest
  audiotest.cc
  $<TARGET_OBJECTS:platform>
)
# (platform_audio.cc, the SAI5/codec side, is in the platform library)
target_include_directories(imx8mn-audiotest PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${TARGET_DIR}
  ${MDRIVLIB}/target/imx8mn
  ${MDRIVLIB}
  ${LIBDIR}/cpputil
  ${LIBDIR}/cmsis/Core_AArch64/Include
  ${LIBDIR}/cmsis-device/imx8mn6/Include
  ${MCUX}/common
  ${MCUX}/imx8mn6
  ${MCUX}/ii2c
  ${MCUX}/sdma
)
target_compile_definitions(imx8mn-audiotest PRIVATE IMX8MN CORE_CA53 CPU_MIMX8MN6DVTJZ_ca53 RUN_SECONDS=${RUN_SECONDS}
  I2C_RETRY_TIMES=100000U)
target_compile_options(imx8mn-audiotest PRIVATE -O2 -Wall)
target_link_options(imx8mn-audiotest PRIVATE
  -T${CMAKE_CURRENT_LIST_DIR}/linker.ld
  -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/imx8mn-audiotest.map
  -Wl,--no-warn-rwx-segments
  --specs=nosys.specs
)
set_target_properties(imx8mn-audiotest PROPERTIES SUFFIX ".elf" LINK_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/linker.ld)
add_custom_command(TARGET imx8mn-audiotest POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:imx8mn-audiotest> ${CMAKE_CURRENT_BINARY_DIR}/imx8mn-audiotest.bin
  COMMAND ${CMAKE_SIZE_UTIL} $<TARGET_FILE:imx8mn-audiotest>
)
if(TFTP_DIR)
  add_custom_command(TARGET imx8mn-audiotest POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/imx8mn-audiotest.bin ${TFTP_DIR}/imx8mn-audiotest.bin
  )
endif()
