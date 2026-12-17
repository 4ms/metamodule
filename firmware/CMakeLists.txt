cmake_minimum_required(VERSION 3.22)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/ccache.cmake)

# Hardware platform (the presets set this):
#   mp1: MetaModule (STM32MP15x: Cortex-A7 + M4), the rest of this file
#   mp2: MetaModule Pro (STM32MP25x: Cortex-A35 + M33), cmake/mp2.cmake
#   imx8m: MetaModule Pro "prox" (i.MX8M Nano: Cortex-A53 + M7), cmake/imx8m.cmake
set(METAMODULE_PLATFORM "mp1" CACHE STRING "Hardware platform to build for")
set_property(CACHE METAMODULE_PLATFORM PROPERTY STRINGS mp1 mp2 imx8m)

if(METAMODULE_PLATFORM STREQUAL "mp2")
  include(cmake/mp2.cmake)
  return()
elseif(METAMODULE_PLATFORM STREQUAL "imx8m")
  include(cmake/imx8m.cmake)
  return()
elseif(NOT METAMODULE_PLATFORM STREQUAL "mp1")
  message(FATAL_ERROR "Unknown METAMODULE_PLATFORM: ${METAMODULE_PLATFORM} (use mp1, mp2 or imx8m)")
endif()

set(CMAKE_BUILD_TYPE "RelWithDebInfo")

project(
  MetaModule
  VERSION 0.10
  DESCRIPTION "MetaModule"
  LANGUAGES C CXX ASM
)

#
# Git commit hash
#
include(cmake/CheckGit.cmake)
CheckGitSetup()

#
# Main Application
#
set(M4_BIN_PATH ${CMAKE_CURRENT_BINARY_DIR}/mp1corem4/medium)
set(A7_BIN_PATH ${CMAKE_CURRENT_BINARY_DIR}/mp1corea7/medium)

add_subdirectory(src/core_m4 ${M4_BIN_PATH})
add_subdirectory(src ${A7_BIN_PATH})

#
# Symbol table
#

set(SYMBOLS_FILE ${CMAKE_CURRENT_BINARY_DIR}/a7_symbols.yaml)
set(API_SYMBOL_NAMES_FILE ${CMAKE_CURRENT_LIST_DIR}/metamodule-plugin-sdk/api-symbols.txt)
# Appends to out_var every library target defined in dir or its subdirectories
function(collect_library_targets dir out_var)
  get_property(targets DIRECTORY ${dir} PROPERTY BUILDSYSTEM_TARGETS)
  set(libs ${${out_var}})
  foreach(target ${targets})
    get_target_property(type ${target} TYPE)
    if(type MATCHES "^(STATIC|SHARED|MODULE|OBJECT)_LIBRARY$")
      list(APPEND libs ${target})
    endif()
  endforeach()
  get_property(subdirs DIRECTORY ${dir} PROPERTY SUBDIRECTORIES)
  foreach(subdir ${subdirs})
    collect_library_targets(${subdir} libs)
  endforeach()
  set(${out_var} ${libs} PARENT_SCOPE)
endfunction()

# The export libraries and the libraries built in their directories (jansson,
# nanovg, ...)
set(SYMBOLS_LIBS)
foreach(export_lib vcv_plugin_export coreproc_plugin_export hardware_support)
  get_target_property(export_lib_dir ${export_lib} SOURCE_DIR)
  collect_library_targets(${export_lib_dir} SYMBOLS_LIBS)
endforeach()

# Their object files, and those of main.elf's fs/dirent/. These are the files
# the current build compiles, so objects left in the build dir by another branch
# aren't scanned.
set(SYMBOLS_OBJFILES $<FILTER:$<TARGET_OBJECTS:main.elf>,INCLUDE,/fs/dirent/>)
foreach(lib ${SYMBOLS_LIBS})
  list(APPEND SYMBOLS_OBJFILES $<TARGET_OBJECTS:${lib}>)
endforeach()

add_custom_target(
  new-api-sym-list
  COMMAND flashing/dump_syms.py
          --objfile ${SYMBOLS_OBJFILES}
          --keep-list ${CMAKE_CURRENT_LIST_DIR}/flashing/api-keep-list.txt
          --elf $<TARGET_FILE:main.elf>
          --text-out ${API_SYMBOL_NAMES_FILE}
		  #-v
  DEPENDS main.elf
  COMMENT "Creating new API symbol list file in the SDK directory ${API_SYMBOL_NAMES_FILE}"
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  VERBATIM USES_TERMINAL COMMAND_EXPAND_LISTS
)

add_custom_command(
  OUTPUT ${SYMBOLS_FILE}
  COMMAND flashing/find_syms.py
          --symbols ${API_SYMBOL_NAMES_FILE}
          --elf $<TARGET_FILE:main.elf>
          --out ${SYMBOLS_FILE}
          # -v
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/flashing/zero-term.py
          --in ${SYMBOLS_FILE} --out ${SYMBOLS_FILE}
  COMMAND ${CMAKE_OBJCOPY} --update-section .symlist=${SYMBOLS_FILE} $<TARGET_FILE:main.elf> $<TARGET_FILE:main.elf>
  # The objcopy above modifies main.elf (our dependency) in place, leaving it
  # newer than our declared output. Touch the output last so this command is
  # not considered out-of-date on every build.
  COMMAND ${CMAKE_COMMAND} -E touch ${SYMBOLS_FILE}
  DEPENDS main.elf ${API_SYMBOL_NAMES_FILE}
  COMMENT "Generating table of API symbol addresses and installing in firmware binary"
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  VERBATIM USES_TERMINAL
)

#
# Asset Dir
#

cmake_path(SET ASSET_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set(ASSET_IMG_FILENAME  assets.uimg)
cmake_path(APPEND ASSET_IMG_PATH  "${CMAKE_CURRENT_BINARY_DIR}" "${ASSET_IMG_FILENAME}")

# CONFIGURE_DEPENDS makes cmake re-glob at build time: modified files re-run
# the tar via DEPENDS, and added/deleted files trigger a reconfigure.
file(GLOB_RECURSE ASSET_FILES CONFIGURE_DEPENDS ${ASSET_DIR}/*)

# Make a file listing all asset files, so we rebuild the asset image if a file is added
# since timestamps don't show if a file is copied in since can be older than the image
string(REPLACE ";" "\n" ASSET_FILE_LIST "${ASSET_FILES}")
set(ASSET_FILE_LIST_FILE ${CMAKE_CURRENT_BINARY_DIR}/asset-files.txt)
file(CONFIGURE OUTPUT ${ASSET_FILE_LIST_FILE} CONTENT "${ASSET_FILE_LIST}\n" @ONLY)

# Copies vcv_ports/BRAND/plugin.json to assets/BRAND/plugin.json when a submodule's copy changes
include(${CMAKE_CURRENT_SOURCE_DIR}/vcv_ports/sync_plugin_jsons.cmake)

# The assets are staged into the build dir before being tarred, so that each built-in
# brand's plugin-mm.json can have its element-group members rewritten from enumerator
# names ("CutoffKnob") into typed indices ("elem:3"). The names are resolved against
# the firmware's own debug info, the same way the plugin SDK resolves them for a
# .mmplugin. Staging doesn't change the assets/ source tree (only the plugin.json sync
# above does).
set(ASSET_STAGE_DIR ${CMAKE_CURRENT_BINARY_DIR}/staged-assets)
set(RESOLVE_ELEMENT_GROUPS ${CMAKE_CURRENT_SOURCE_DIR}/metamodule-plugin-sdk/scripts/resolve_element_groups.py)

file(GLOB ASSET_MM_JSONS CONFIGURE_DEPENDS ${ASSET_DIR}/*/plugin-mm.json)

set(RESOLVE_GROUPS_COMMANDS "")
foreach(mm_json IN LISTS ASSET_MM_JSONS)
  cmake_path(GET mm_json PARENT_PATH brand_dir)
  cmake_path(GET brand_dir FILENAME brand)
  list(APPEND RESOLVE_GROUPS_COMMANDS
    COMMAND ${RESOLVE_ELEMENT_GROUPS}
            --in ${mm_json}
            --out ${ASSET_STAGE_DIR}/${brand}/plugin-mm.json
            --elf $<TARGET_FILE:main.elf>
  )
endforeach()

add_custom_command(
  OUTPUT ${ASSET_IMG_PATH}
  COMMAND ${SYNC_PLUGIN_JSONS_COMMAND}
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${ASSET_STAGE_DIR}
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${ASSET_DIR} ${ASSET_STAGE_DIR}
  ${RESOLVE_GROUPS_COMMANDS}
  COMMAND cd ${ASSET_STAGE_DIR} && ${CMAKE_COMMAND} -E tar -cf ${ASSET_IMG_PATH}.tar .
  COMMAND cd ${CMAKE_CURRENT_SOURCE_DIR} && flashing/uimg_header.py --name Assets ${ASSET_IMG_PATH}.tar ${ASSET_IMG_PATH}
  DEPENDS ${ASSET_FILES} ${ASSET_FILE_LIST_FILE} ${SYNC_PLUGIN_JSONS_SOURCES} ${RESOLVE_ELEMENT_GROUPS} main.elf
  COMMENT "Creating assets uimg file"
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  VERBATIM USES_TERMINAL
)

add_custom_target(asset-image ALL DEPENDS ${ASSET_IMG_PATH})


#
# Package Release
#
set(RELEASE_TARGET_DIR   ${CMAKE_CURRENT_BINARY_DIR}/metamodule-firmware)

set(RELEASE_AS_ARCHIVE             ${CMAKE_CURRENT_BINARY_DIR}/metamodule-${GIT_FIRMWARE_VERSION_TAG}-assets.zip)
set(RELEASE_FW_ARCHIVE             ${CMAKE_CURRENT_BINARY_DIR}/metamodule-${GIT_FIRMWARE_VERSION_TAG}-firmware.zip)
set(RELEASE_FW_AS_ARCHIVE          ${CMAKE_CURRENT_BINARY_DIR}/metamodule-${GIT_FIRMWARE_VERSION_TAG}-firmware-assets.zip)
set(RELEASE_FW_AS_BL_ARCHIVE       ${CMAKE_CURRENT_BINARY_DIR}/metamodule-${GIT_FIRMWARE_VERSION_TAG}-firmware-assets-bl.zip)
set(RELEASE_FW_AS_WIFI_ARCHIVE     ${CMAKE_CURRENT_BINARY_DIR}/metamodule-${GIT_FIRMWARE_VERSION_TAG}-firmware-assets-wifi.zip)
set(RELEASE_FW_AS_BL_WIFI_ARCHIVE  ${CMAKE_CURRENT_BINARY_DIR}/metamodule-${GIT_FIRMWARE_VERSION_TAG}-firmware-assets-bl-wifi.zip)
set(RELEASE_WIFI_ARCHIVE           ${CMAKE_CURRENT_BINARY_DIR}/metamodule-${GIT_FIRMWARE_VERSION_TAG}-wifi.zip)

set(MANIFEST_FILENAME metamodule.json)
set(MAIN_FW_FILENAME ${CMAKE_CURRENT_BINARY_DIR}/main.uimg)
set(MAIN_FULL_UIMG ${CMAKE_CURRENT_BINARY_DIR}/main-full.uimg)

# Full (uncompressed) multi-record uimg with all A7 and M4 segments
add_custom_command(
  OUTPUT ${MAIN_FULL_UIMG}
  COMMAND flashing/elf_to_uimg.py
          --m4 $<TARGET_FILE:main_m4.elf>
          --a7 $<TARGET_FILE:main.elf>
          ${MAIN_FULL_UIMG}
  DEPENDS main.elf main_m4.elf ${SYMBOLS_FILE} AlwaysCheckGit
  COMMENT "Creating combined uimg file"
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  VERBATIM USES_TERMINAL
)

# Named target so the selfextract subdirectory can depend on the full uimg
# across directories without creating a dependency cycle
add_custom_target(main-full-uimg DEPENDS ${MAIN_FULL_UIMG})

# Wrap it in the self-extracting LZ4 stub; the flashed/booted image is the stub
add_subdirectory(flashing/selfextract)

add_custom_command(
  OUTPUT ${MAIN_FW_FILENAME}
  COMMAND flashing/elf_to_uimg.py
          --a7 $<TARGET_FILE:selfextract_stub.elf>
          ${MAIN_FW_FILENAME}
  COMMAND cp ${MAIN_FW_FILENAME} ${CMAKE_CURRENT_BINARY_DIR}/main-uimg.bin #Jlink and Ozone require .bin extension
  COMMAND ls -l ${MAIN_FW_FILENAME}
  DEPENDS selfextract_stub.elf ${MAIN_FULL_UIMG}
  COMMENT "Creating self-extracting uimg file"
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  VERBATIM USES_TERMINAL
)

add_custom_command(
  OUTPUT ${RELEASE_AS_ARCHIVE} ${RELEASE_FW_AS_ARCHIVE} ${RELEASE_FW_AS_BL_ARCHIVE} ${RELEASE_FW_AS_WIFI_ARCHIVE} ${RELEASE_FW_AS_BL_WIFI_ARCHIVE}

  # Assets
  COMMAND ${CMAKE_CURRENT_LIST_DIR}/flashing/manifest_generator.py
                                   --version         "${GIT_FIRMWARE_VERSION_TAG}"
                                   --assets          "${ASSET_IMG_PATH}"
                                   "${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME}"
  COMMAND ${CMAKE_COMMAND} -E tar cf ${RELEASE_AS_ARCHIVE} --format=zip -- 
                                    ${RELEASE_TARGET_DIR}/${ASSET_IMG_FILENAME} 
                                    ${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME} 
                                    && rm -rf ${RELEASE_TARGET_DIR}

  # Firmware
  COMMAND ${CMAKE_CURRENT_LIST_DIR}/flashing/manifest_generator.py
                                   --version         "${GIT_FIRMWARE_VERSION_TAG}"
                                   --app             "${MAIN_FW_FILENAME}"
                                   "${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME}"
  COMMAND ${CMAKE_COMMAND} -E tar cf ${RELEASE_FW_ARCHIVE} --format=zip -- 
                                        ${RELEASE_TARGET_DIR}/main.uimg 
                                        ${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME} 
                                        && rm -rf ${RELEASE_TARGET_DIR}

  # Firmware+Assets
  COMMAND ${CMAKE_CURRENT_LIST_DIR}/flashing/manifest_generator.py
                                   --version         "${GIT_FIRMWARE_VERSION_TAG}"
                                   --assets          "${ASSET_IMG_PATH}"
                                   --app             "${MAIN_FW_FILENAME}"
                                   "${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME}"
  COMMAND ${CMAKE_COMMAND} -E tar cf ${RELEASE_FW_AS_ARCHIVE} --format=zip -- 
                                        ${RELEASE_TARGET_DIR}/main.uimg 
                                        ${RELEASE_TARGET_DIR}/${ASSET_IMG_FILENAME} 
                                        ${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME} 
                                        && rm -rf ${RELEASE_TARGET_DIR}

  # Firmware+Assets+Bootloaders
  COMMAND ${CMAKE_CURRENT_LIST_DIR}/flashing/manifest_generator.py
                                   --version         "${GIT_FIRMWARE_VERSION_TAG}"
                                   --fsbl            "${CMAKE_CURRENT_LIST_DIR}/bootloader/mp1-boot/build/fsbl.stm32"
                                   --dfu             "${CMAKE_CURRENT_LIST_DIR}/bootloader/mp1-usb-dfu/build/usbdfu.uimg"
                                   --assets          "${ASSET_IMG_PATH}"
                                   --app             "${MAIN_FW_FILENAME}"
                                   "${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME}"
  COMMAND ${CMAKE_COMMAND} -E tar cf ${RELEASE_FW_AS_BL_ARCHIVE} --format=zip -- 
                                        ${RELEASE_TARGET_DIR}/main.uimg 
                                        ${RELEASE_TARGET_DIR}/${ASSET_IMG_FILENAME} 
                                        ${RELEASE_TARGET_DIR}/fsbl.stm32
                                        ${RELEASE_TARGET_DIR}/usbdfu.uimg
                                        ${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME} 
                                        && rm -rf ${RELEASE_TARGET_DIR}

  # Firmware+Assets+Wifi
  COMMAND ${CMAKE_CURRENT_LIST_DIR}/flashing/manifest_generator.py
                                   --version         "${GIT_FIRMWARE_VERSION_TAG}"
                                   --assets          "${ASSET_IMG_PATH}"
                                   --app             "${MAIN_FW_FILENAME}"
                                   --wifi_bootloader "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-bootloader.bin"
                                   --wifi_app        "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-application.bin"
                                   --wifi_filesystem "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-filesystem.img"
                                   "${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME}"
  COMMAND ${CMAKE_COMMAND} -E tar cf ${RELEASE_FW_AS_WIFI_ARCHIVE} --format=zip -- 
                                        ${RELEASE_TARGET_DIR} 
                                        && rm -rf ${RELEASE_TARGET_DIR}

  # Firmware+Assets+Bootloaders+Wifi
  COMMAND ${CMAKE_CURRENT_LIST_DIR}/flashing/manifest_generator.py
                                   --version         "${GIT_FIRMWARE_VERSION_TAG}"
                                   --fsbl            "${CMAKE_CURRENT_LIST_DIR}/bootloader/mp1-boot/build/fsbl.stm32"
                                   --dfu             "${CMAKE_CURRENT_LIST_DIR}/bootloader/mp1-usb-dfu/build/usbdfu.uimg"
                                   --assets          "${ASSET_IMG_PATH}"
                                   --app             "${MAIN_FW_FILENAME}"
                                   --wifi_bootloader "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-bootloader.bin"
                                   --wifi_app        "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-application.bin"
                                   --wifi_filesystem "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-filesystem.img"
                                   "${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME}"
  COMMAND ${CMAKE_COMMAND} -E tar cf ${RELEASE_FW_AS_BL_WIFI_ARCHIVE} --format=zip -- 
                                        ${RELEASE_TARGET_DIR} 
                                        && rm -rf ${RELEASE_TARGET_DIR}

  # Wifi only
  COMMAND ${CMAKE_CURRENT_LIST_DIR}/flashing/manifest_generator.py
                                   --version         "${GIT_FIRMWARE_VERSION_TAG}"
                                   --wifi_bootloader "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-bootloader.bin"
                                   --wifi_app        "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-application.bin"
                                   --wifi_filesystem "${CMAKE_CURRENT_LIST_DIR}/src/wifi/flasher/images/wifi-filesystem.img"
                                   "${RELEASE_TARGET_DIR}/${MANIFEST_FILENAME}"
  COMMAND ${CMAKE_COMMAND} -E tar cf ${RELEASE_WIFI_ARCHIVE} --format=zip -- 
                                        ${RELEASE_TARGET_DIR} 
                                        && rm -rf ${RELEASE_TARGET_DIR}

  DEPENDS ${MAIN_FW_FILENAME} ${ASSET_IMG_PATH} bootloader bootloader-dfu AlwaysCheckGit
  COMMENT "Creating releases at ${CMAKE_CURRENT_BINARY_DIR}/metamodule-${GIT_FIRMWARE_VERSION_TAG}-*.zip"
  VERBATIM USES_TERMINAL
)

add_custom_target(
  combined-uimg ALL
  DEPENDS ${MAIN_FW_FILENAME} ${RELEASE_AS_ARCHIVE} ${RELEASE_FW_AS_ARCHIVE} ${RELEASE_FW_AS_BL_ARCHIVE} ${RELEASE_FW_AS_BL_WIFI_ARCHIVE}
)


#
# Bootloaders: MP1-Boot and MP1-DFU-USB
#
if ("${TOOLCHAIN_BASE_DIR}" STREQUAL "")
	set(BOOTLOADER_TOOLCHAIN_OPT "")
else()
	set(BOOTLOADER_TOOLCHAIN_OPT "TOOLCHAIN_DIR=${TOOLCHAIN_BASE_DIR}/")
endif()

add_custom_target(
  bootloader
  COMMAND make --no-print-directory BOARD_CONF=../board_conf/mmp11_with_expanders_conf.hh ${BOOTLOADER_TOOLCHAIN_OPT}
  COMMENT "Building MP1-Boot (FSBL)"
  WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/bootloader/mp1-boot
  VERBATIM
)

add_custom_target(
  bootloader-dfu
  COMMAND make --no-print-directory BOARD_CONF=board_conf/mmp11_conf.hh ${BOOTLOADER_TOOLCHAIN_OPT}
  COMMENT "Building DFU Bootloader"
  WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/bootloader/mp1-usb-dfu
  VERBATIM
)

#
# Tests
#
set(LIBDIR ${PROJECT_SOURCE_DIR}/lib)

add_custom_target(
  tests ALL
  COMMAND cd ${PROJECT_SOURCE_DIR} && make --no-print-directory -f tests/Makefile -j8
  COMMAND cd ${LIBDIR}/patch-serial && make --no-print-directory -f tests/Makefile -j8
  COMMAND cd ${PROJECT_SOURCE_DIR}/lib/CoreModules/4ms/core/axoloti-wrapper && make --no-print-directory -f tests/Makefile -j8
  COMMAND make --no-print-directory -C ${PROJECT_SOURCE_DIR}/lib/CoreModules/tests all
  COMMAND make --no-print-directory -C ${PROJECT_SOURCE_DIR}/lib/CoreModules/4ms/tests all
  COMMAND make --no-print-directory -C ${PROJECT_SOURCE_DIR}/metamodule-plugin-sdk/core-interface/tests all
  COMMENT "Running unit tests"
  VERBATIM USES_TERMINAL
)
file(
  GLOB
  tests_clean_files
  CONFIGURE_DEPENDS
  "${PROJECT_SOURCE_DIR}/tests/build/*"
  "${LIBDIR}/patch-serial/tests/build/*"
  "${PROJECT_SOURCE_DIR}/lib/CoreModules/tests/build"
  "${PROJECT_SOURCE_DIR}/lib/CoreModules/4ms/tests/build"
  "${PROJECT_SOURCE_DIR}/lib/CoreModules/4ms/core/axoloti-wrapper/tests/build/*"
  "${PROJECT_SOURCE_DIR}/metamodule-plugin-sdk/core-interface/tests/build"
)
set_target_properties(tests PROPERTIES ADDITIONAL_CLEAN_FILES "${tests_clean_files}")

add_custom_target(
  dep_tests
  COMMAND cd ${LIBDIR}/cpputil && make --no-print-directory -f tests/Makefile -j8
  COMMAND cd ${PROJECT_SOURCE_DIR}/lib/mdrivlib && make --no-print-directory -f tests/Makefile -j8
  BYPRODUCTS ${PROJECT_SOURCE_DIR}/lib/mdrivlib/tests/build/* ${LIBDIR}/cpputil/tests/build/*
  VERBATIM USES_TERMINAL
)

set_property(
  DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
  APPEND
  PROPERTY ADDITIONAL_CLEAN_FILES
           ${PROJECT_SOURCE_DIR}/tests/build
           ${PROJECT_SOURCE_DIR}/lib/mdrivlib/tests/build
           ${LIBDIR}/cpputil/tests/build
           ${LIBDIR}/patch-serial/tests/build
           ${PROJECT_SOURCE_DIR}/lib/CoreModules/tests/build
           ${PROJECT_SOURCE_DIR}/lib/CoreModules/4ms/tests/build
           ${PROJECT_SOURCE_DIR}/metamodule-plugin-sdk/core-interface/tests/build
)

#
# Flashing/installing
#
include(flashing/flashing.cmake)

#
# Simulator shortcut
#
add_custom_target(
  simulate
  COMMAND make && ./build/simulator -s ../firmware/build/assets.uimg
  WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/../simulator 
  VERBATIM USES_TERMINAL
)

#
# minBlep tables for vcv modules
#

add_custom_target(
  gen_minblep
  COMMAND cd ${PROJECT_SOURCE_DIR}/../shared/gen_minblep && cmake -B build -GNinja && cmake --build build --target
          generate_minblep_files
  COMMENT "Regenerating minBlep tables"
  VERBATIM USES_TERMINAL
)
