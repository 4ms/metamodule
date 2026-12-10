# MetaModule ProX firmware (Pro using the i.MX8M Nano)

Firmware for the MetaModule Pro hardware (the p1 prototype's panel, jack board, controls and screen) with an NXP
i.MX8M Nano: 4x Cortex-A53 (AArch64, non-secure EL1 under NXP's TF-A) + Cortex-M7. It mirrors the MP2 firmware
(`docs/firmware-mp2.md`), and is meant to replace it if all goes well: the A53s take the A35s' role, the M7 the M33's.

It's built from the same `firmware/` directory as MP1 and MP2, selected by the `METAMODULE_PLATFORM` CMake
variable (`imx8m`: the `prox*` presets set it). The A53 binary is built by `firmware/cmake/imx8m.cmake`, and the
M7 firmware is a separate CMake project in `firmware/src/core_m7/`, built as an ExternalProject and embedded in
the A53 image.

Until the i.MX8MN is wired to a p1 board, it runs on the **8MNANOLPD4-EVK**, with a PCM3168 codec module on
J1003 (`src/prox/conf/README.md`).

## Building

From `firmware/`:

```
cmake --preset prox-evk -DTFTP_DIR=/private/tftpboot
cmake --build --preset prox-evk

# OR:

make PRESET=prox-evk
```

The `prox` preset is for the p1 board; its i.MX8MN pins aren't assigned yet, so it builds with the EVK's (and
says so).

Produces `build-prox-evk/main_a53.elf` and `build-prox-evk/main.bin`, with the M7 image (`core_m7/main_m7.bin`)
embedded. With `TFTP_DIR` set, `main.bin` is copied there after each build.

As on MP2, the assets image (module faceplates, fonts) is embedded: MP1's `build/assets.uimg` (set
`PROX_ASSETS_UIMG` to use another) with the SVGs from `firmware/assets-svg/`, so build MP1 first. The plugin API
symbols are MP2's (`metamodule-plugin-sdk/api-symbols-mp2.txt`): prox runs MP2's `.mm2plugin` files.

## Running

At the EVK's U-Boot prompt:

```
tftp 0x40480000 main.bin && dcache off && icache off && go 0x40480000
```

Or, from `firmware/`, whatever the board is running (U-Boot, Linux, prox, or hung):

```
make jflash-imx
```

That builds, resets the board (a watchdog reset, through the OpenOCD that's running: e.g. `openocd -f
interface/jlink.cfg -c "transport select jtag; adapter speed 4000" -f target/imx8m.cfg`), stops U-Boot's autoboot,
and runs the command above (`flashing/jflash-imx.py`). The console can stay open in a terminal: the script then only
types at U-Boot, and the output shows there.

The console is UART2 (the EVK's USB debug port, first interface). The M7's own UART (UART4, the second
interface) only has its startup line and fault reports.

## What runs

- **A53 core 0:** starts everything (CPU clock to 1.5 GHz, the M7), then plays the audio, as on MP1 and MP2:
  `src/audio/audio.cc` in the SDMA interrupt, on the codec (SAI5, `mdrivlib`'s i.MX8MN `SaiTdmPeriph` and
  `CodecPCM3168`). It plays its share of the patch, and signals cores 2 and 3 to play theirs. Its main loop also
  sends core 1's and the M7's console output to the UART.
- **A53 core 1:** the GUI (MP2's `Ui` and `LvglDisplay`, so MP1's pages). Unlike MP1 and MP2, it doesn't play
  modules: once a block, the audio signals it (an SGI) only to read the patch's text displays and MIDI feedback
  params for the GUI (`src/core_a53/gui_elements_reader.hh`). Plugins load as on MP2. It can be navigated from the
  console (arrows or a/d turn, Enter clicks, Backspace is Back). It also brings up the display (below), and the GPU.
- **A53 cores 2, 3:** play their shares of the patch, and nothing else (`src/core_a53/audio_cores.cc`). They poll for
  core 0's commands instead of taking SGIs (`MDRIVLIB_SMP_POLL`). The engine sees 3 cores; mdrivlib's
  `MDRIVLIB_SMP_AUX_CORES` (0b1100) maps its aux cores 1 and 2 to cores 2 and 3 (`cmake/imx8m.cmake`).
  The cores synchronize every sample, so the slowest sets the pace: a core taking interrupts (and running the GUI
  in between) would slow them all. In imx8mn-player's measurements, 3 polling cores beat 4 with SGIs for most
  patches. Sloth Drone plays at 19% load this way, 29% with MP2's layout (core 0, and core 1 by SGI with the GUI).
  Later: switch to 4 cores (core 1 by SGI) when the load nears 100%, and try "static plus stealing" (a core that
  finishes early takes modules from another's list).
- **Modules' async threads** (`src/core_a53/async_thread_control.cc`): as on MP1, a 2kHz timer interrupt runs
  them, here each core's own generic timer (the EL1 physical timer). Core 0 runs the tasks of modules that play on
  core 0 (the audio's interrupt preempts them); core 1 runs the others' (they interrupt the GUI). Not cores 2 and 3:
  a task would hold up their polling. Pausing (for a patch load) is a flag each core's interrupt checks.
- **M7:** patch storage (MP1's `PatchStorage`, as MP2's M33 runs it: `src/core_m7/storage_messages.hh`) on the SD
  card (uSDHC2) and the NOR flash volume (LittleFS, as MP1 and MP2, at the same offsets: `src/fs/norflash_layout.hh`).
  The NOR flash is on FlexSPI (mdrivlib's `target/imx8mn/drivers/flexspi_nor.hh`, under prox's
  `src/prox/drivers/qspi_flash_driver.hh`): the EVK's MT25QU256 (32MB), at 66MHz, quad reads. A blank flash is
  formatted at boot, with the default patches. The calibration data in it isn't read yet (the A53s would need it
  from the M7): the defaults are used.
- **M7, modules' file access:** as MP1's M4, the M7 does the modules' libc file access on the SD card and USB drive
  (`fopen("sdc:/...")` etc.: `src/fs/module_fs_message_handler.hh`). The A53s send each call to it
  (`src/fs/syscall/fs_syscall_proxy.cc`, through `src/prox/fs_proxy.hh`) on two channels, with a 128KB buffer each:
  one for core 0, and one for the other cores. Cores 2 and 3 share core 1's, so a module that opens a file in its
  `update()` on one of them could collide with a request from core 1.
- **M7, USB:** as on MP1 and MP2, on the USB OTG1 port (the EVK's USB-C data port, not the power one). The EVK's
  USB-C port controller, a PTN5110 (`lib/mdrivlib/drivers/tcpci.hh`), decides the role, as the p1's FUSB302 does on
  MP1 and MP2 (`src/core_m7/usb/usb_manager.hh`). The GUI's USB role setting picks dual role, host only or device only.
  - As a device (a computer is attached): USB MIDI + console. MP1's USB classes and device manager, on the ST USB
    Device Library, as MP2's M33. The low level is mdrivlib's driver for the i.MX8MN's controller (a ChipIdea core),
    which has the API of ST's HAL PCD (`target/imx8mn/drivers/usb_pcd.h`), so `src/core_m7/usbd_conf.cc` is MP2's with
    a few changes. While a computer has the USB console open, it gets the console instead of the UART (the A53s and
    the M7 share that flag: `console/console_routing.hh`).
  - As a host (a device is attached, and we source VBUS): a USB MIDI device or a USB drive, as MP1: MP1's
    `UsbHostManager` (`src/core_m7/usb/usb_host_manager.hh`, without the 5V pin) and class drivers, on the ST USB Host
    Library. The low level is mdrivlib's EHCI driver, which has the API of ST's HAL HCD
    (`target/imx8mn/drivers/usb_hcd.h`), so `src/core_m7/usbh_conf.cc` is MP1's. The USB drive is a patch volume.
  - Hubs (`src/usb/hub_host.hh`): behind a hub, one MIDI device and one USB drive at once, and a hub behind that hub
    (two levels). Each device has its own host handle, sharing the EHCI driver (`usbh_conf.cc`). A second device of
    the same class, or a hub behind the second hub, is skipped. Not working yet: a full speed hub behind a high speed
    one hangs the M7.
  - USB MIDI goes to and from the patch (`src/core_m7/panel_controls.hh`: MP2's PanelControls, MIDI only so far).
- **Not yet:** the panel's controls, the p1's USB-C controller (FUSB302: the p1 build is a USB device whenever VBUS is
  present), USB hubs more than 2 levels deep, DIN5 MIDI, jack sense, the p1's panel (its timing and init sequence), the p1's NOR flash (conf/qspi_flash_conf.hh), WiFi.

## Display

The LCDIF scans the framebuffer (ARGB8888) out to the MIPI DSI host (Samsung DSIM), as Linux and NXP U-Boot drive
them (mdrivlib's `target/imx8mn/drivers/`: `display_mix.hh` for the power domains, clocks and resets, `lcdif.hh`,
`mipi_dsim.hh`). Core 1 starts it (`start_display()` in `src/core_a53/aux_core.cc`).

On the EVK: the DSI connector (J801), NXP's DSI to HDMI adapter (an ADV7535, which the M7 sets up over I2C2 at boot:
`lib/mdrivlib/drivers/adv7535.hh`), and an HDMI monitor, at 1080p60 on 4 lanes. (720p doesn't work: with 4 lanes,
the ADV7533/7535 needs pixel clocks above ~80MHz.) The GUI (1280x720) is in the middle of the 1920x1080 framebuffer,
unrotated. Now and then a boot showed each line shifted by ~50 pixels (the line's end at the left edge). A guess at
the cause: the bridge's timing generator was reset before the DSI stream ran. So the M7 now restarts it once the A53s
report the display running (`SharedIndex::display_started`), as Linux's bridge enable does. Not yet seen to fix it. On the p1, the panel (720x1280, rotated) isn't driven yet.

## GPU

The GPU is a Vivante GC7000UL (model 0x7000, rev 0x6203). `lib/etna` (from stm32mp2-baremetal's `gpu/`, see its
README) runs it, through prox's port (`src/core_a53/gpu/`): mdrivlib's `GpuMix` powers and clocks it (600MHz, as
Linux runs it), the GPU's MMU maps the DDR. Core 1 owns it.

- `-DPROX_GPU_TEST=ON`: core 1 runs the GPU tests before the GUI (`src/core_a53/gpu/gpu_test.cc`). The RS engine
  (fills, blits, format conversion) and the 3D pipe (triangles, color interpolation, depth, textures, the spinning
  cube) pass. The compute kernels don't: they use the vision extension (EVIS) instructions of the STM32MP25's GPU,
  which this one doesn't seem to have.
- `-DPROX_GPU_GUI=ON` (EVK only, unrotated): the GUI's flush on the GPU. LVGL renders in direct mode into a full-screen
  RGB565 buffer, and the RS copies each changed area into the framebuffer, converting it to ARGB8888
  (`gpu_flush.hh`). Measured (scrolling the patch view): 0.73ms per refresh's flush, against 1.16ms on the CPU. The
  GUI isn't GPU-bound: interaction refreshes take about 2ms, page changes 12-17ms (rendering). On the p1, the rotated
  flush on the CPU costs only about 20% more per pixel.

## Inter-core

The shared objects are MP2's (`src/core_intercom/shared_index.hh`), in `_SHAREDMEM`, non-cacheable on both CPUs.
The STM32MP's HSEM and IPCC, which MetaModule's shared code uses, are emulated by mdrivlib's i.MX8MN target
(`lib/mdrivlib/target/imx8mn/drivers/`):

- `hsem.hh`: `HWSemaphore` on the SEMA4 (16 gates; a gate knows which CPU holds it: the A53s are processor 1, the
  M7 processor 2), plus a per-CPU process ID, as the HSEM has. Its unlock interrupts are an event flag in shared
  memory and a Messaging Unit (MU) interrupt.
- `ipcc.hh`: the IPCC's half-duplex channels: a flag per channel in shared memory, and an MU interrupt.
- `intercore_hw.hh`: the shared block they use, at `_INTERCORE_HW`, and the M7's boot breadcrumbs.

## Memory

The memory map is `system/linker/memory_prox.ld` (`src/prox-stubs/ld.h` brings it into C++):

| Region | Address | |
|---|---|---|
| A53 image | 0x40480000-0x55FFFFFF | code, data, bss, stacks, `.noncachable` (DMA descriptors) |
| (OP-TEE) | 0x56000000-0x57FFFFFF | unmapped |
| A53 heap | 0x58000000-0x7FFFFFFF | 640MB |
| (reserved) | 0x80000000-0x81FFFFFF | unused: see below |
| Shared | 0x82000000-0x83FFFFFF | non-cacheable on both |
| DMA buffers | 0x84000000-0x841FFFFF | audio, A53 non-cacheable |
| Framebuffers | 0x86000000-0x87FFFFFF | |
| M7 | 0x88000000-0x89FFFFFF | its code, data and heap; its stack is in its DTCM |

Found on the EVK, all with NXP's boot image:

- **0x80000000-0x80FFFFFF** (where Linux device trees reserve the M7's memory) is restricted by the boot firmware:
  the uSDHC's DMA and the debugger's memory port can't read or write it. The M7 can run from it, but a DMA into its
  data is lost. So nothing is there.
- **The M7's TCMs** can't be reached by other bus masters while the M7 runs: A53 reads return a stale word, and DMA
  writes are lost. So the M7's DMA buffers are never on its stack (the SD card driver bounces them).
- **The M7's write-back cache:** dirty lines written back to DDR never arrive. Memory still held what was there
  before, even after `SCB_CleanDCache()`. Its own memory is mapped write-through instead
  (`src/core_m7/system_init.cc`). NXP's own M7 examples don't cache DDR at all.
- **UART2** (the console) is the A53s' only (TF-A's RDC setup): the M7 can't write to it, so the A53s send its
  console buffer on. UART4 is the M7's.
- **Clock gates** (CCM_CCGRn) have a setting per RDC domain, and a write only changes the writer's own: the A53s are
  domain 0, the M7 (and the debugger's M7 port) domain 1. The USB controller's gate is off after boot, and an access to
  it then never completes: it hangs whatever made it (the debugger's AHB port did, until the gate went on).

## Layout

prox's files in `firmware/` (each mirrors MP2's):

- `src/core_a53/`, `src/core_m7/`: the A53 and M7 applications (MP2: `src/core_a35/`, `src/core_m33/`)
- `src/prox/`: board conf (MP2: `src/pro/`)
- `src/prox-stubs/`: prox versions of MP1 headers, found first in the include paths (MP2: `src/mp2-stubs/`)
- `cmake/imx8m.cmake`, `cmake/arch_imx8mna53.cmake`, `cmake/arch_imx8mnm7.cmake` (MP2: `cmake/mp2.cmake`,
  `cmake/arch_mp25x*.cmake`)
- `system/linker/memory_prox.ld`, `system/linker/imx8mn_ca53.ld`, `system/linker/imx8mn_cm7.ld`
- `system/sbrk_ca53.cc`, `system/reent_ca53.cc`: the A53s' heap and per-process runtime state
- `lib/mdrivlib/target/imx8mn` (both CPUs), `imx8mn_ca53`, `imx8mn_cm7`

Shared with MP2 (generic AArch64): `system/lock_aarch64.cc`, `system/eh_frame_aarch64.cc`,
`src/dynload/exidx_registry_aarch64.cc`; and with MP2's M33: `system/sbrk_coproc.cc`.
