# i.MX8MN bare-metal headless player

Runs the headless simulator patch player bare-metal on the four A53s of the 8MNANOLPD4-EVK.

What it does:
1. Raises VDD_ARM to 1.00V and the A53 clock to 1.5 GHz (same as `imx8mn-bringup` does).
2. Registers the built-in plugins, parses and loads the patches built into the image.
3. Runs each patch alone on core 0.
4. Runs patches 0-3 on cores 0-3 at the same time.

Each run processes `RUN_SECONDS` (default 10) seconds of silence at 48 kHz, in blocks of 32 as
`main-headless.cc` does, and prints the time and the load (time / audio duration).

## Build

```
cmake -B build -G Ninja -DTFTP_DIR=/private/tftpboot
cmake --build build
```

Options: `-DPLAYER_PATCHES="A;B;C;D"` (names in `patches/default/`, without `.yml`), `-DRUN_SECONDS=n`.

One-time U-boot setup for TFTP:
```
setenv bringup 'tftp 0x40480000 imx8mn-player.bin && dcache off && icache off && go 0x40480000'
saveenv
```

## Run

At the U-Boot prompt:
```
run bringup
```

## Results (2026-11-30)

Same four patches, 10 s of audio each. 
The Linux numbers are from running the headless simulator at `/home/root/metamodule` on the EVK,
cpu governor set to `performance` (1.5 GHz), and pinned with `taskset`.


| Patch | Linux alone | Bare-metal alone | Linux, 4 at once | Bare-metal, 4 at once |
|---|---|---|---|---|
| Djembe4verb (16 modules) | 2338 ms (23.4%) | 1767 ms (17.7%) | 2192 ms | 1786 ms |
| Braids-Quad (5) | 960 ms (9.6%) | 795 ms (8.0%) | 880 ms | 793 ms |
| EnOscPoly4 (10) | 5756 ms (57.6%) | 5234 ms (52.3%) | 5691 ms | 5240 ms |
| Befaco4msPlayground (12) | 3255 ms (32.6%) | 2983 ms (29.8%) | 3127 ms | 3068 ms |

Bare-metal is 8-24% faster alone, and running all four cores at once costs it 0-3%.

Not like for like:
- Compiler: the Linux binary was built natively on the EVK, with `-O3 -ffast-math` and no LTO. This
  build uses GCC 15.2 with `-mcpu=cortex-a53 -Ofast`, and LTO for the brands (vcv_ports turns it on when
  cross-compiling). Some of the difference is the compiler, not the OS.
- Under Linux, running alone is slower than four at once (the DDR clock scales with load, as seen in
  Phase 0). Bare-metal keeps U-Boot's DDR setting (3200 MT/s).
- The audio output isn't compared with Linux's (the checksums printed are only a sanity check).

