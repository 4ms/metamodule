# etna

A baremetal API for Vivante GPUs, in the shape of libdrm's etnaviv API (buffer objects, command streams,
submission), with Mesa's operations ported onto it: RS fill/blit/resolve, compute shaders on the shader cores, and
the 3D pipe. See `etna.hh`.

## Where it's from

[stm32mp2-baremetal](https://github.com/danngreen/stm32mp2-baremetal)'s `gpu/` (commit 0383230), written for the
STM32MP25's GC8000 Nano Ultra VIP (rev 0x6205). License: see `LICENSE` (MIT, with parts based on Mesa and etnaviv).

## MetaModule changes

- The platform is the application's `etna_port.hh` (prox: `src/core_a53/gpu/etna_port.hh`): `print()`/`Hex`,
  `udelay()`, the generic timer, cache maintenance, and `etna::port`: where the GPU's registers are, its power and
  clocks (`port::power_up()`, in place of the STM32MP25's VDDGPU/PLL3/RCC/RIF bring-up), the buffer pool, the
  command ring (non-cacheable), the IRQ, whether to use the GPU MMU and which DDR it maps.
- `gpu_io.hh` takes the register base from the port.
- `blit_rect()`: an RS blit between rectangles of two surfaces with their own offsets, strides and formats (e.g.
  R5G6B5 to A8R8G8B8: prox's GUI flush). `Format` has R5G6B5 and X8R8G8B8.
- `Gpu::init()` prints the feature words, and the MMU is optional (`port::UseMmu`).
- Not here: the STM32MP25-only parts (PMIC, DDR performance monitor, clock sweeps) and the example's `main.cc` (prox's
  tests are `src/core_a53/gpu/gpu_test.cc`).

The comments still describe the STM32MP25 where it was the reference.

## prox (i.MX8MN)

The GPU is a GC7000UL (model 0x7000, rev 0x6203, customer 0x4), at 0x38000000, powered and clocked by mdrivlib's
`GpuMix` (target/imx8mn/drivers/gpu_mix.hh). Built in with `-DPROX_GPU_TEST=ON`, which runs the tests on core 1
before the GUI.
