# MetaModule prox: i.MX8M Nano, 4x Cortex-A53 (AArch64) + Cortex-M7. The MetaModule Pro firmware for the i.MX8MN,
# on the pro p1 hardware. Mirrors cmake/mp2.cmake (MP2, "pro": STM32MP25x).
# Included by the top-level CMakeLists.txt when METAMODULE_PLATFORM is imx8m (cmake --preset prox).
#
# The A53 application is built here. The M7 firmware (src/core_m7) needs the arm-none-eabi toolchain, so it's a
# separate CMake project, built as an ExternalProject and embedded in the A53 image.

if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/aarch64-none-elf-gcc.cmake)
endif()

set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "")

project(
  MetaModuleProx
  VERSION 0.1
  DESCRIPTION "MetaModule prox (i.MX8M Nano)"
  LANGUAGES C CXX ASM
)

set(FWDIR ${PROJECT_SOURCE_DIR}) # used by shared CMakeLists (e.g. src/gui/slsexport), as in MP1 and MP2
set(MDRIVLIB ${FWDIR}/lib/mdrivlib)
set(MCUX ${FWDIR}/lib/mcux-drivers)

include(cmake/arch_imx8mna53.cmake)
set_arch_flags()

# prox runs on p1 (the pro's board), with the 8MNANOLPD4-EVK's compute SOM on an adapter in place of the mp257
# brainboard (firmware/imx8mn-bringup/ref/imx8mn-adaptor; pins: src/prox/conf/p1_pins.hh). Or on the EVK itself (with
# a PCM3168 module on J1003):
#   cmake --preset prox-evk
option(PROX_EVK "Build for the 8MNANOLPD4-EVK instead of the pro p1 board" OFF)
if(PROX_EVK)
  add_compile_definitions(PROX_EVK)
  message(STATUS "Building for the 8MNANOLPD4-EVK (not pro p1)")
else()
  message(STATUS "Building for pro p1, with the i.MX8MN SOM adapter")
endif()

# Copy main.bin here after each build, for loading over TFTP (see docs/firmware-prox.md)
set(TFTP_DIR "" CACHE PATH "Copy main.bin here after each build (e.g. /private/tftpboot)")

# Console log level for pr_err(), pr_warn(), etc. (the A53s; the M7 has M7_LOG_LEVEL, below)
set(LOG_LEVEL WARN CACHE STRING "Console log level")
# The M7's own (it prints little, so more of it is useful): USB, storage, MIDI
set(M7_LOG_LEVEL DEBUG CACHE STRING "Console log level for the M7")
set_property(CACHE M7_LOG_LEVEL PROPERTY STRINGS DUMP TRACE DEBUG INFO WARN ERROR NONE)
include(cmake/log_levels.cmake)
enable_logging()

set(PROX_DEVICE_DIR ${PROJECT_SOURCE_DIR}/lib/cmsis-device/imx8mn6)

# Include paths for the device headers, the MCUX drivers, and mdrivlib, used by every target. Same name as MP1's
# and MP2's, since shared CMakeLists (e.g. src/hardware_support) link to it.
# mdrivlib's i.MX8MN targets come before mdrivlib itself: their drivers/*.hh replace mdrivlib's STM32 ones.
add_library(mdrivlib_interface INTERFACE)
target_include_directories(mdrivlib_interface INTERFACE
  src/core_a53
  ${MDRIVLIB}/target/imx8mn_ca53
  ${MDRIVLIB}/target/imx8mn
  ${MDRIVLIB}
  ${FWDIR}/lib/cmsis/Core_AArch64/Include
  ${PROX_DEVICE_DIR}/Include
  ${MCUX}/common
  ${MCUX}/imx8mn6
  ${MCUX}/ii2c
  ${MCUX}/sdma
  lib/cpputil
)

#
# NXP MCUX drivers (the ones the A53s use)
add_library(prox_mcux OBJECT
  ${MCUX}/common/fsl_common.c
  ${MCUX}/common/fsl_common_arm.c
  ${MCUX}/imx8mn6/fsl_clock.c
  ${MCUX}/ii2c/fsl_i2c.c
  ${MCUX}/sdma/fsl_sdma.c
)
target_link_libraries(prox_mcux PUBLIC mdrivlib_interface)
target_compile_definitions(prox_mcux PRIVATE I2C_RETRY_TIMES=100000U)
# SDMA registers take 32-bit addresses: the driver casts pointers (all below 4GB here) to uint32_t
target_compile_options(prox_mcux PRIVATE -Wno-pointer-to-int-cast -Wno-unused-variable -Wno-sign-compare)

#
# mdrivlib drivers

add_library(prox_mdrivlib OBJECT
  ${MDRIVLIB}/target/imx8mn/drivers/i2c.cc
  ${MDRIVLIB}/target/imx8mn_ca53/drivers/codec_PCM3168.cc
  ${MDRIVLIB}/target/imx8mn_ca53/drivers/hal_cnt.cc
  ${MDRIVLIB}/target/imx8mn_ca53/drivers/interrupt_handler.cc
  ${MDRIVLIB}/target/imx8mn_ca53/boot/startup_ca53.s
  ${MDRIVLIB}/target/imx8mn_ca53/boot/aux_core_startup.s
  ${MDRIVLIB}/target/imx8mn_ca53/boot/el2.S
  ${MDRIVLIB}/target/imx8mn_ca53/boot/vectors.S
  ${MDRIVLIB}/target/imx8mn_ca53/boot/irq_init.c
  ${MDRIVLIB}/target/imx8mn_ca53/boot/esr_decode.cc
)
target_link_libraries(prox_mdrivlib PUBLIC mdrivlib_interface)
target_include_directories(prox_mdrivlib PRIVATE src/prox)

#
# LVGL (same library and config as MP1, with overrides in src/core_a53/lv_conf.h)

set(LV_CONF_PATH ${PROJECT_SOURCE_DIR}/src/core_a53/lv_conf.h CACHE STRING "" FORCE)
add_subdirectory(lib/lvgl ${CMAKE_CURRENT_BINARY_DIR}/lvgl)
target_link_libraries(lvgl PRIVATE mdrivlib_interface)

target_include_directories(lvgl PRIVATE lib/fatfs/source src/fs/fatfs)

#
# MetaModule GUI

add_subdirectory(src/gui/slsexport ${CMAKE_CURRENT_BINARY_DIR}/slsexport)
target_include_directories(ui_lvgl PRIVATE lib)

#
# App libraries: the same ones MP1's A7 app and MP2's A35 app use

set(LIBDIR ${FWDIR}/lib)

set(CMSISCORE ${FWDIR}/lib/cmsis)
add_subdirectory(lib/cmsis-dsp ${CMAKE_CURRENT_BINARY_DIR}/cmsis-dsp)

add_subdirectory(lib/thorvg ${CMAKE_CURRENT_BINARY_DIR}/thorvg)

# VCV Rack adaptor
add_subdirectory(vcv_plugin ${CMAKE_CURRENT_BINARY_DIR}/vcv_plugin)
# References what plugins may use but the firmware doesn't, so it's linked in (same as MP1 and MP2)
target_sources(vcv_plugin_export PRIVATE vcv_plugin/export/src/keep-symbols.cc)
target_compile_definitions(vcv_plugin_export PRIVATE CORE_CA53)
# The panel's conf/ headers (e.g. the GUI's styles.hh needs PanelDef), before src/ as for a53_core
target_include_directories(vcv_plugin_internal BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/prox)
# conf/midi_ports_conf.hh: the MIDI ports that modules can choose
target_include_directories(vcv_plugin_export BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/prox)

# Brands: VCV Rack plugins ported to MetaModule (built-in unless OMIT_BRAND_x or BUILD_DYN_PLUGIN_x is set)
add_subdirectory(vcv_ports ${CMAKE_CURRENT_BINARY_DIR}/vcv_ports)

# 4ms modules
add_subdirectory(lib/CoreModules/4ms ${CMAKE_CURRENT_BINARY_DIR}/CoreModules-4ms)
target_link_libraries(CoreModules-4ms PRIVATE ThorVG)

# Patch format and serialization
add_subdirectory(lib/patch-serial ${CMAKE_CURRENT_BINARY_DIR}/patch-serial)

if(NOT TARGET jansson)
  add_subdirectory(lib/jansson ${CMAKE_CURRENT_BINARY_DIR}/jansson)
endif()

add_subdirectory(lib/CoreModules ${CMAKE_CURRENT_BINARY_DIR}/CoreModules)

if(NOT TARGET cpputil::cpputil)
  add_subdirectory(lib/cpputil ${CMAKE_CURRENT_BINARY_DIR}/cpputil)
endif()

add_subdirectory(coreproc_plugin ${CMAKE_CURRENT_BINARY_DIR}/coreproc_plugin)

#
# Cortex-M7 firmware: a separate project (arm-none-eabi toolchain), embedded in the A53 image

include(ExternalProject)
ExternalProject_Add(
  core_m7
  SOURCE_DIR ${PROJECT_SOURCE_DIR}/src/core_m7
  BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/core_m7
  CMAKE_ARGS -DPROX_EVK=${PROX_EVK} -DLOG_LEVEL=${M7_LOG_LEVEL} -DM7_EXTRA_DEFS=${M7_EXTRA_DEFS}
  INSTALL_COMMAND ""
  BUILD_ALWAYS ON
  BUILD_BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/core_m7/main_m7.bin
)
set(M7_BIN ${CMAKE_CURRENT_BINARY_DIR}/core_m7/main_m7.bin)

#
# A53 application: MP2's A35 app, on the i.MX8MN

# Git commit hash (git_version.h)
include(cmake/CheckGit.cmake)
CheckGitSetup()

# Same as MP1's hardware_support (system API for plugins), with prox versions of the hardware parts
add_library(hardware_support STATIC
  src/core_a53/hardware_support/random.cc
  src/core_a53/hardware_support/memory.cc
  src/hardware_support/time.cc
  src/hardware_support/filesystem_helpers.cc
)
target_link_libraries(hardware_support PRIVATE mdrivlib_interface)
target_compile_options(hardware_support PRIVATE -fno-function-sections -fno-data-sections)

set(METAMODULE_FW_DIR ${FWDIR})
include(src/shared_sources.cmake)

add_library(
  a53_core OBJECT
  src/core_a53/main.cc
  src/core_a53/aux_core.cc
  src/core_a53/audio_cores.cc
  src/core_a53/system_init.cc
  src/core_a53/mmu.cc
  src/core_a53/m7_firmware.S
  src/core_a53/assets_image.S
  src/core_a53/async_thread_control.cc
  src/core_a53/console.cc
  src/core_a53/cycle_counter.cc
  src/core_a53/static_buffers.cc
  src/core_a53/no_plugins.cc
  src/core_a53/gettimeofday.cc
  src/fs/syscall/fs_syscall_proxy.cc
  src/fs/syscall/syscalls.cc
  src/fs/syscall/filedesc_manager.cc
  src/fs/syscall/filesystem.cc
  src/fs/dirent/dirent.cc
  src/audio/audio.cc
  ${MM_SHARED_CORE_SOURCES}
  ${MM_SHARED_APP_SOURCES}
  src/gui/pages/file_browser/file_browser_adaptor.cc
  src/fs/fatfs/fattime.cc
  src/dynload/dynloader.cc
  src/dynload/exidx_registry_aarch64.cc
  system/sbrk_ca53.cc
  system/lock_aarch64.cc
  system/reent_ca53.cc
  system/eh_frame_aarch64.cc
  system/time.cc
  system/libc_stub.c
  ${CMAKE_BINARY_DIR}/checkgit/git_version.cpp
)

target_link_libraries(
  a53_core
  PUBLIC mdrivlib_interface
         lvgl::lvgl
         ui_lvgl
         CoreModules
         "$<LINK_LIBRARY:WHOLE_ARCHIVE,CoreModules-4ms>"
         "$<LINK_LIBRARY:WHOLE_ARCHIVE,coreproc_plugin_export>"
         "$<LINK_LIBRARY:WHOLE_ARCHIVE,hardware_support>"
         metamodule::patch-serial
         cpputil
         ThorVG
         vcv_plugin
         vcv_ports
)

# Same as MP1 (src/CMakeLists.txt)
include(vcv_ports/brands.cmake)
foreach(brand ${brands})
  if(DEFINED BUILD_DYN_PLUGIN_${brand})
    target_compile_definitions(a53_core PRIVATE -DBUILD_DYN_PLUGIN_${brand})
  elseif(DEFINED OMIT_BRAND_${brand})
    target_compile_definitions(a53_core PRIVATE -DOMIT_BRAND_${brand})
  else()
    target_compile_definitions(a53_core PRIVATE -DBUILD_INTERNAL_${brand})
  endif()
endforeach()
add_dependencies(a53_core core_m7)
target_compile_definitions(a53_core PUBLIC CPPUTIL_STATIC_STRING_USE_STD_STRING SUPPRESS_HIL_MESSAGES=1)
# Audio on cores 0, 2 and 3, with 2 and 3 polling for core 0's commands; core 1 runs the GUI (core_a53/aux_core.cc,
# audio_cores.hh). mdrivlib's SMP (target/imx8mn_ca53/drivers/smp.hh) and the engine's core count come from these.
target_compile_definitions(a53_core PUBLIC MDRIVLIB_SMP_NUM_CORES=3 MDRIVLIB_SMP_AUX_CORES=0b1100 MDRIVLIB_SMP_POLL)
# Plugins are AArch64 ELF64 shared objects (src/dynload/elf_process/elf_types.hh): MP2's .mm2plugin files
target_compile_definitions(a53_core PUBLIC METAMODULE_ELF64)

# The GPU (src/core_a53/gpu): the etna library (lib/etna, from stm32mp2-baremetal), on the GC7000UL.
#   PROX_GPU_GUI: the GUI's flush on the GPU (LVGL direct mode; the GPU copies and converts each area to the framebuffer)
#   PROX_GPU_TEST: the GPU tests, run by core 1 before the GUI (they draw in the framebuffer, outside the GUI's area)
option(PROX_GPU_GUI "The GUI's flush on the GPU" OFF)
option(PROX_GPU_TEST "Run the GPU tests at startup" OFF)
if(PROX_GPU_GUI OR PROX_GPU_TEST)
  target_sources(
    a53_core
    PRIVATE lib/etna/etna.cc
            lib/etna/etna_compute.cc
            lib/etna/etna_3d.cc
            lib/etna/gpu_mmuv2.cc
            src/core_a53/gpu/etna_port.cc
            src/core_a53/gpu/gpu.cc
  )
  target_include_directories(a53_core PRIVATE lib/etna src/core_a53/gpu)
  target_compile_definitions(a53_core PRIVATE PROX_GPU)
endif()
if(PROX_GPU_GUI)
  target_sources(a53_core PRIVATE src/core_a53/gpu/gpu_flush.cc)
  target_compile_definitions(a53_core PRIVATE PROX_GPU_GUI)
endif()
if(PROX_GPU_TEST)
  target_sources(a53_core PRIVATE lib/etna/etna_3d_tests.cc src/core_a53/gpu/gpu_test.cc)
  target_compile_definitions(a53_core PRIVATE PROX_GPU_TEST)
endif()
set_source_files_properties(
  src/core_a53/m7_firmware.S PROPERTIES COMPILE_DEFINITIONS "M7_FIRMWARE_BIN=\"${M7_BIN}\"" OBJECT_DEPENDS ${M7_BIN}
)

# The assets image is embedded in the firmware image (src/core_a53/assets_image.S), as on MP2: the MP1 build's
# image, with the SVG faceplates and components (assets-svg/) in place of the PNG ones.
set(PROX_ASSETS_UIMG ${FWDIR}/build/assets.uimg CACHE FILEPATH "Assets image to add the SVGs to and embed in the firmware")
if(EXISTS ${PROX_ASSETS_UIMG})
  set(PROX_ASSETS_STAGE_DIR ${CMAKE_CURRENT_BINARY_DIR}/staged-assets)
  set(PROX_EMBEDDED_ASSETS_UIMG ${CMAKE_CURRENT_BINARY_DIR}/assets.uimg)
  file(GLOB_RECURSE PROX_SVG_ASSET_FILES CONFIGURE_DEPENDS ${FWDIR}/assets-svg/*)
  # The list of SVG files: it changes when a file is added or removed, which the files' own timestamps don't show
  string(REPLACE ";" "\n" PROX_SVG_ASSET_LIST "${PROX_SVG_ASSET_FILES}")
  set(PROX_SVG_ASSET_LIST_FILE ${CMAKE_CURRENT_BINARY_DIR}/svg-asset-files.txt)
  file(CONFIGURE OUTPUT ${PROX_SVG_ASSET_LIST_FILE} CONTENT "${PROX_SVG_ASSET_LIST}\n" @ONLY)

  add_custom_command(
    OUTPUT ${PROX_EMBEDDED_ASSETS_UIMG}
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${PROX_ASSETS_STAGE_DIR}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${PROX_ASSETS_STAGE_DIR}
    # The tar is after the 64-byte uimg header
    COMMAND dd if=${PROX_ASSETS_UIMG} of=${PROX_EMBEDDED_ASSETS_UIMG}.tar bs=64 skip=1 status=none
    COMMAND ${CMAKE_COMMAND} -E chdir ${PROX_ASSETS_STAGE_DIR} ${CMAKE_COMMAND} -E tar -xf ${PROX_EMBEDDED_ASSETS_UIMG}.tar
    COMMAND ${CMAKE_COMMAND} -DDIR=${PROX_ASSETS_STAGE_DIR} -P ${FWDIR}/cmake/remove_png_assets.cmake
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${FWDIR}/assets-svg ${PROX_ASSETS_STAGE_DIR}
    COMMAND ${CMAKE_COMMAND} -E chdir ${PROX_ASSETS_STAGE_DIR} ${CMAKE_COMMAND} -E tar -cf ${PROX_EMBEDDED_ASSETS_UIMG}.tar .
    COMMAND ${FWDIR}/flashing/uimg_header.py --name Assets ${PROX_EMBEDDED_ASSETS_UIMG}.tar ${PROX_EMBEDDED_ASSETS_UIMG}
    DEPENDS ${PROX_ASSETS_UIMG} ${PROX_SVG_ASSET_FILES} ${PROX_SVG_ASSET_LIST_FILE} ${FWDIR}/cmake/remove_png_assets.cmake
    COMMENT "Creating assets uimg file with SVGs"
    VERBATIM
  )

  set_source_files_properties(
    src/core_a53/assets_image.S PROPERTIES COMPILE_DEFINITIONS "ASSETS_IMAGE=\"${PROX_EMBEDDED_ASSETS_UIMG}\""
                                           OBJECT_DEPENDS ${PROX_EMBEDDED_ASSETS_UIMG}
  )
else()
  message(WARNING "No assets image at ${PROX_ASSETS_UIMG}: the firmware will have no module images or fonts. "
                  "Build MP1 first (cmake --preset full && cmake --build --preset full), then re-run cmake.")
endif()
# LVGL's headers OR together values from different enums (deprecated in C++20); MP1 silences this too
target_compile_options(
  a53_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-enum-conversion -Wno-deprecated-anon-enum-enum-conversion>
)

target_include_directories(
  a53_core
  PUBLIC src/prox-stubs # first: stands in for drivers and features prox doesn't have yet
         src/prox # before src, so prox's conf/ headers are found before the shared ones in src/conf/
         src
         .
         src/console
         src/params
         src/fs
         lib
         lib/fatfs/source
         src/fs/fatfs
         ${CMAKE_BINARY_DIR}/checkgit
)
# mdrivlib's drivers and system/ use the conf headers too
target_include_directories(prox_mdrivlib PRIVATE src/prox-stubs src src/core_a53)

# (Linking the a53_core OBJECT library adds its objects, and the libraries it links)
add_executable(main_a53.elf $<TARGET_OBJECTS:prox_mdrivlib> $<TARGET_OBJECTS:prox_mcux>)
target_link_libraries(main_a53.elf PRIVATE a53_core)

set(LINKER_SCRIPT ${PROJECT_SOURCE_DIR}/system/linker/imx8mn_ca53.ld)
target_link_options(
  main_a53.elf PRIVATE -T${LINKER_SCRIPT} -L${PROJECT_SOURCE_DIR} -Wl,-Map,main_a53.map,--cref -Wl,--no-warn-rwx-segments
)
set_target_properties(main_a53.elf PROPERTIES LINK_DEPENDS "${LINKER_SCRIPT};${PROJECT_SOURCE_DIR}/system/linker/memory_prox.ld")

#
# The symbols plugins can use, as on MP1 and MP2: their names are in the SDK. prox runs MP2's plugins (AArch64,
# .mm2plugin), so it uses MP2's list (api-symbols-mp2.txt, made by MP2's new-api-sym-list-mp2 target). After
# linking, a table of their addresses goes in the firmware's .symlist section (see src/dynload/host_sym_list.hh).

set(PROX_API_SYMBOL_NAMES_FILE ${PROJECT_SOURCE_DIR}/metamodule-plugin-sdk/api-symbols-mp2.txt)
set(PROX_SYMBOLS_FILE ${CMAKE_CURRENT_BINARY_DIR}/a53_symbols.yaml)

if(EXISTS ${PROX_API_SYMBOL_NAMES_FILE})
  set(PROX_INSTALL_SYMLIST
      COMMAND flashing/find_syms.py --symbols ${PROX_API_SYMBOL_NAMES_FILE} --elf $<TARGET_FILE:main_a53.elf> --out
              ${PROX_SYMBOLS_FILE}
      COMMAND flashing/zero-term.py --in ${PROX_SYMBOLS_FILE} --out ${PROX_SYMBOLS_FILE} --pad-to-section $<TARGET_FILE:main_a53.elf> .symlist
      COMMAND ${CMAKE_OBJCOPY} --update-section .symlist=${PROX_SYMBOLS_FILE} $<TARGET_FILE:main_a53.elf>
  )
else()
  message(WARNING "No ${PROX_API_SYMBOL_NAMES_FILE}: the firmware won't be able to load plugins.")
endif()

if(TFTP_DIR)
  set(PROX_COPY_TO_TFTP COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/main.bin ${TFTP_DIR}/main.bin)
endif()

# main.bin: the image U-Boot loads to _A53_IMAGE (0x40480000) and jumps to (see docs/firmware-prox.md)
add_custom_command(
  TARGET main_a53.elf
  POST_BUILD
  ${PROX_INSTALL_SYMLIST}
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:main_a53.elf> ${CMAKE_CURRENT_BINARY_DIR}/main.bin
  ${PROX_COPY_TO_TFTP}
  COMMAND ${CMAKE_SIZE_UTIL} $<TARGET_FILE:main_a53.elf>
  COMMENT "Creating main.bin"
  WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
)

# make jflash-imx: build, then reset the board and run main.bin, whatever it's running (flashing/jflash-imx.py). On
# the EVK over TFTP; on p1 (no Ethernet) over JTAG, through the OpenOCD that's running. The console is found
# automatically on the EVK; for p1's (the adapter's J8), set IMX_CONSOLE.
if(NOT PROX_EVK)
  add_custom_target(
    jflash-imx
    DEPENDS main_a53.elf
    COMMAND python3 flashing/jflash-imx.py --load jtag ${CMAKE_BINARY_DIR}/main.bin
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
    USES_TERMINAL
  )
elseif(TFTP_DIR)
  add_custom_target(
    jflash-imx
    DEPENDS main_a53.elf
    COMMAND python3 flashing/jflash-imx.py
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
    USES_TERMINAL
  )
else()
  add_custom_target(
    jflash-imx
    COMMAND ${CMAKE_COMMAND} -E echo "jflash-imx loads main.bin over TFTP: configure with -DTFTP_DIR=<your TFTP server's directory>"
    COMMAND ${CMAKE_COMMAND} -E false
  )
endif()
