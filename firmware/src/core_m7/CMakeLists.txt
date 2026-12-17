cmake_minimum_required(VERSION 3.22)

# Cortex-M7 firmware for MetaModule prox (i.MX8M Nano). Mirrors src/core_m33 (MP2).
# Built as an ExternalProject of cmake/imx8m.cmake (it needs the arm-none-eabi toolchain, so it can't be a target of
# the A53 project). The A53s embed main_m7.bin and load it to _M7_REGION (system/linker/memory_prox.ld).

set(FWDIR ${CMAKE_CURRENT_LIST_DIR}/../..)

if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE ${FWDIR}/cmake/arm-none-eabi-gcc.cmake)
endif()

set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "")

project(
  MetaModuleProx_M7
  VERSION 0.1
  DESCRIPTION "MetaModule prox Cortex-M7"
  LANGUAGES C CXX ASM
)

# For tests: extra compile definitions (;-separated)
set(M7_EXTRA_DEFS "" CACHE STRING "Extra compile definitions for the M7 (tests)")
if(M7_EXTRA_DEFS)
  add_compile_definitions(${M7_EXTRA_DEFS})
endif()

# The USB host library's MSC transfers one packet per URB, not many (src/usb/usbh_conf.h): our host controller's
# driver moves each transfer through a bounce buffer smaller than the library's multi-packet URBs
add_compile_definitions(USBH_OTG_DMA=0U)

# MSC's zero-copy READs and WRITEs (usbd_msc_scsi.c): at most what one of the device controller's transfer descriptors
# moves (mdrivlib's target/imx8mn/drivers/usb_pcd.cc: MaxTransfer)
add_compile_definitions(MSC_DIRECT_MAX_XFER=16384U)

set(MDRIVLIB ${FWDIR}/lib/mdrivlib)
set(MCUX ${FWDIR}/lib/mcux-drivers)
set(USBDEV_LIBDIR ${FWDIR}/lib/stm32-usb-device-lib)
set(USBHOST_LIBDIR ${FWDIR}/lib/stm32-usb-host-lib)
set(DEVICE ${FWDIR}/lib/cmsis-device/imx8mn6)

include(${FWDIR}/cmake/log_levels.cmake)
enable_logging()

include(${FWDIR}/cmake/arch_imx8mnm7.cmake)
set_arch_flags()

add_executable(
  main_m7.elf
  main.cc
  fault_handlers.cc
  system_init.cc
  write.cc
  console.cc
  panel_controls.cc
  panel_inputs.cc
  ${FWDIR}/src/core_m33/expander_controls.cc
  ${MDRIVLIB}/target/imx8mn_cm7/boot/startup_cm7.cc
  ${MDRIVLIB}/target/imx8mn_cm7/drivers/interrupt_handler.cc
  ${MDRIVLIB}/target/imx8mn_cm7/drivers/hal_tick.cc
  ${MDRIVLIB}/target/imx8mn_cm7/drivers/cycle_counter.cc
  ${MDRIVLIB}/target/imx8mn/drivers/i2c.cc
  ${MCUX}/common/fsl_common.c
  ${MCUX}/common/fsl_common_arm.c
  ${MCUX}/imx8mn6/fsl_clock.c
  ${MCUX}/ii2c/fsl_i2c.c
  ${MCUX}/usdhc/fsl_usdhc.c
  ${MCUX}/flexspi/fsl_flexspi.c
  ${MDRIVLIB}/target/imx8mn/drivers/flexspi_nor.cc
  ${FWDIR}/lib/fatfs/source/ff.c
  ${FWDIR}/lib/fatfs/source/ffunicode.c
  ${FWDIR}/lib/littlefs/lfs.c
  ${FWDIR}/lib/littlefs/lfs_util.c
  ${FWDIR}/src/fs/fatfs/diskio.cc
  ${FWDIR}/src/fs/fatfs/delete_node.cc
  ${FWDIR}/src/fs/fatfs/fattime.cc
  ${FWDIR}/src/fs/helpers.cc
  ${FWDIR}/src/fs/time_convert.cc
  ${FWDIR}/system/sbrk_coproc.cc
  ${FWDIR}/system/libc_stub.c
  # USB device: MP1's classes and device manager, on our usbd_conf.cc (as MP2's M33)
  usbd_conf.cc
  ${MDRIVLIB}/target/imx8mn/drivers/usb_pcd.cc
  ${FWDIR}/src/usb/device_cdc/usb_serial_device.cc
  ${FWDIR}/src/usb/device_composite/usbd_composite.c
  ${FWDIR}/src/usb/device_composite/usbd_composite_desc.c
  ${FWDIR}/src/usb/device_msc/usb_drive_device.cc
  ${FWDIR}/src/usb/device_video/usb_video_device.cc
  ${FWDIR}/src/usb/device_video/usbd_video_desc.c
  ${FWDIR}/src/usb/device_midi/usbd_midi.c
  ${FWDIR}/src/usb/usb_midi_device.cc
  ${USBDEV_LIBDIR}/Core/Src/usbd_core.c
  ${USBDEV_LIBDIR}/Core/Src/usbd_ctlreq.c
  ${USBDEV_LIBDIR}/Core/Src/usbd_ioreq.c
  ${USBDEV_LIBDIR}/Class/MSC/Src/usbd_msc.c
  ${USBDEV_LIBDIR}/Class/MSC/Src/usbd_msc_bot.c
  ${USBDEV_LIBDIR}/Class/MSC/Src/usbd_msc_data.c
  ${USBDEV_LIBDIR}/Class/MSC/Src/usbd_msc_scsi.c
  ${USBDEV_LIBDIR}/Class/CDC/Src/usbd_cdc.c
  ${USBDEV_LIBDIR}/Class/VIDEO/Src/usbd_video.c
  # USB host: MP1's class drivers on ST's USB host library, on our usbh_conf.cc (EHCI)
  usbh_conf.cc
  ${MDRIVLIB}/target/imx8mn/drivers/usb_hcd.cc
  ${FWDIR}/src/usb/usbh_midi.cc
  ${FWDIR}/src/usb/usbh_midi_jacks.cc
  ${FWDIR}/src/usb/midi_jack_parse.cc
  ${USBHOST_LIBDIR}/Class/MSC/Src/usbh_msc.c
  ${USBHOST_LIBDIR}/Class/MSC/Src/usbh_msc_bot.c
  ${USBHOST_LIBDIR}/Class/MSC/Src/usbh_msc_scsi.c
  ${USBHOST_LIBDIR}/Core/Src/usbh_core.c
  ${USBHOST_LIBDIR}/Core/Src/usbh_ctlreq.c
  ${USBHOST_LIBDIR}/Core/Src/usbh_ioreq.c
  ${USBHOST_LIBDIR}/Core/Src/usbh_pipes.c
)

target_include_directories(
  main_m7.elf
  PRIVATE ${CMAKE_CURRENT_LIST_DIR}
          ${FWDIR}/src/prox-stubs
          ${FWDIR}/src/prox # before src, so prox's conf/ headers are found before the shared ones in src/conf/
          ${FWDIR}/src
          ${FWDIR}
          ${FWDIR}/src/console
          ${FWDIR}/src/params
          ${FWDIR}/lib
          ${FWDIR}/lib/patch-serial
          ${FWDIR}/metamodule-plugin-sdk/core-interface
          ${FWDIR}/lib/fatfs/source
          ${FWDIR}/src/fs/fatfs
          ${FWDIR}/src/usb
          ${FWDIR}/src/usb/device_composite
          ${USBHOST_LIBDIR}/Core/Inc
          ${USBHOST_LIBDIR}/Class/MSC/Inc
          ${USBDEV_LIBDIR}/Core/Inc
          ${USBDEV_LIBDIR}/Class/MSC/Inc
          ${USBDEV_LIBDIR}/Class/CDC/Inc
          ${USBDEV_LIBDIR}/Class/VIDEO/Inc
          ${MDRIVLIB}/target/imx8mn_cm7
          ${MDRIVLIB}/target/imx8mn
          ${MDRIVLIB}
          ${FWDIR}/lib/cpputil
          ${FWDIR}/lib/cmsis/Include
          ${DEVICE}/Include
          ${DEVICE}/Include/periph
          ${MCUX}/common
          ${MCUX}/imx8mn6
          ${MCUX}/ii2c
          ${MCUX}/flexspi
          ${MCUX}/usdhc
)

set(LINKER_SCRIPT ${FWDIR}/system/linker/imx8mn_cm7.ld)
target_link_options(
  main_m7.elf PRIVATE
  -T${LINKER_SCRIPT}
  -L${FWDIR}
  -Wl,-Map,main_m7.map,--cref
  --specs=nano.specs
  --specs=nosys.specs
)
set_target_properties(main_m7.elf PROPERTIES LINK_DEPENDS "${LINKER_SCRIPT};${FWDIR}/system/linker/memory_prox.ld")

set_source_files_properties(${FWDIR}/lib/littlefs/lfs.c PROPERTIES COMPILE_OPTIONS "-Wno-unused-function")
set_source_files_properties(${MCUX}/usdhc/fsl_usdhc.c ${MCUX}/ii2c/fsl_i2c.c ${MCUX}/imx8mn6/fsl_clock.c
  PROPERTIES COMPILE_OPTIONS "-Wno-unused-variable;-Wno-sign-compare;-Wno-double-promotion")

add_custom_command(
  TARGET main_m7.elf
  POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:main_m7.elf> main_m7.bin
  COMMAND ${CMAKE_SIZE_UTIL} $<TARGET_FILE:main_m7.elf>
  BYPRODUCTS main_m7.bin
  COMMENT "Creating main_m7.bin"
)

# fsl_flexspi.c would turn on its clock gate through a FLEXSPI_CLOCKS table the i.MX8MN's headers don't have:
# mdrivlib's FlexSpiNor sets up the clock root and gate itself
set_source_files_properties(${MCUX}/flexspi/fsl_flexspi.c PROPERTIES COMPILE_DEFINITIONS FSL_SDK_DISABLE_DRIVER_CLOCK_CONTROL=1)
