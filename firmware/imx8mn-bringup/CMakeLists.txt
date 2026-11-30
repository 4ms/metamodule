# i.MX8MN A53 bring-up test. Standalone: configure from this directory with
#   cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=../cmake/aarch64-none-elf-gcc.cmake
#   cmake --build build
cmake_minimum_required(VERSION 3.22)

if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/../cmake/aarch64-none-elf-gcc.cmake)
endif()

project(imx8mn-bringup LANGUAGES C CXX ASM)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(FWDIR ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(MDRIVLIB ${FWDIR}/lib/mdrivlib)
set(TARGET_DIR ${MDRIVLIB}/target/imx8mn_ca53)
set(MCUX ${FWDIR}/lib/mcux-drivers)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

add_executable(imx8mn-bringup
  main.cc
  console.cc
  mmu.cc
  ${TARGET_DIR}/boot/startup_ca53.s
  ${TARGET_DIR}/boot/aux_core_startup.s
  ${TARGET_DIR}/boot/el2.S
  ${TARGET_DIR}/boot/vectors.S
  ${TARGET_DIR}/boot/irq_init.c
  ${TARGET_DIR}/boot/esr_decode.cc
  ${TARGET_DIR}/drivers/interrupt_handler.cc
  ${TARGET_DIR}/drivers/hal_cnt.cc
  ${MCUX}/common/fsl_common.c
  ${MCUX}/common/fsl_common_arm.c
  ${MCUX}/imx8mn6/fsl_clock.c
  ${MCUX}/ii2c/fsl_i2c.c
)

target_include_directories(imx8mn-bringup PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${MDRIVLIB}
  ${TARGET_DIR}
  ${FWDIR}/lib/cpputil
  ${FWDIR}/lib/cmsis/Core_AArch64/Include
  ${FWDIR}/lib/cmsis-device/imx8mn6/Include
  ${MCUX}/common
  ${MCUX}/imx8mn6
  ${MCUX}/ii2c
)

target_compile_definitions(imx8mn-bringup PRIVATE
  IMX8MN
  CORE_CA53
  CPU_MIMX8MN6DVTJZ_ca53
  I2C_RETRY_TIMES=100000U # MCUX ii2c: give up on a stuck bus instead of waiting forever
)

set(MCU_FLAGS
  -mcpu=cortex-a53
  -mlittle-endian
  -mfix-cortex-a53-835769
  -mfix-cortex-a53-843419
)

target_compile_options(imx8mn-bringup PRIVATE
  ${MCU_FLAGS}
  -ffunction-sections
  -fdata-sections
  -fno-common
  -Wall
  -Werror=return-type
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti -fno-threadsafe-statics>
  $<$<CONFIG:Debug>:-O0 -g3>
  $<$<CONFIG:RelWithDebInfo>:-O2 -g3>
  $<$<CONFIG:Release>:-O2>
)

target_link_options(imx8mn-bringup PRIVATE
  ${MCU_FLAGS}
  -T${CMAKE_CURRENT_SOURCE_DIR}/linker.ld
  -nostartfiles
  -Wl,--gc-sections
  -Wl,--fix-cortex-a53-843419
  -Wl,--no-warn-rwx-segments
  -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/imx8mn-bringup.map
  --specs=nosys.specs
)

set_target_properties(imx8mn-bringup PROPERTIES SUFFIX ".elf" LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/linker.ld)

add_custom_command(TARGET imx8mn-bringup POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:imx8mn-bringup> ${CMAKE_CURRENT_BINARY_DIR}/imx8mn-bringup.bin
  COMMAND ${CMAKE_SIZE_UTIL} $<TARGET_FILE:imx8mn-bringup>
)

# Optional: copy the .bin to a TFTP server's directory after each build, for U-Boot's tftp command.
#   cmake -B build -DTFTP_DIR=/private/tftpboot
set(TFTP_DIR "" CACHE PATH "Copy imx8mn-bringup.bin here after each build (e.g. /private/tftpboot)")
if(TFTP_DIR)
  add_custom_command(TARGET imx8mn-bringup POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/imx8mn-bringup.bin ${TFTP_DIR}/imx8mn-bringup.bin
  )
endif()
