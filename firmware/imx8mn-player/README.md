# i.MX8MN bare-metal headless player

Runs the headless simulator patch player bare-metal on the four A53s of the 8MNANOLPD4-EVK.

What it does:
1. Raises VDD_ARM to 1.00V and the A53 clock to 1.5 GHz (same as `imx8mn-bringup` does), and starts the
   Cortex-M7 with the firmware bundled in the image (see "Cortex-M7" below).
2. Registers the built-in plugins, loads the plugins on the SD card and tests each of their modules (see
   "Plugins" below), then parses and loads the patches: the ones on the SD card if it has any (see "Patches on
   the SD card"), otherwise the ones built into the image (`PLAYER_PATCHES`).
3. Runs each patch, split across N cores the way the MetaModule firmware splits a patch (the engine's
   load balancer assigns modules to cores; every sample core 0 signals the other cores to play theirs,
   then they exchange cable values).
4. With N = 1: runs patches 0-3 on cores 0-3 at the same time (one patch per core).

There's an image for each N: `imx8mn-player-<N>core.bin` (N = 1-4), where the other cores take an SGI for
each command as on MP1/MP2, and `imx8mn-player-<N>core-poll.bin` (N = 2-4), where they poll for commands
instead.

Each run processes `RUN_SECONDS` (default 10) seconds of silence at 48 kHz, in blocks of 32 as
`main-headless.cc` does, and prints the time and the load (time / audio duration).

**Live mode:** if the PCM3168 codec board is connected (see "Audio test" below), the player plays the patches
on it in real time instead: each for `LIVE_SECONDS` (default 10), round and round. The SDMA interrupt runs the
patch for each 32-frame block on core 0 (which signals the other cores every sample, as above), with codec
inputs 1-6 on the patch's audio inputs 1-6 and its audio outputs 1-8 on the codec's outputs (volts <-> codec
samples with the firmware's default calibration, not inverted). Every second it prints the load (the time in
the interrupt as a percentage of a block, 667 us), average and maximum, late blocks and SAI FIFO errors.

## Build

```
cmake -B build -DTFTP_DIR=/private/tftpboot
cmake --build build
```

Options: `-DPLAYER_PATCHES="A;B;C;D"` (names in `patches/default/`, without `.yml`: the patches built in, for
when the SD card has none), `-DRUN_SECONDS=n`, `-DLIVE_SECONDS=n`.

One-time U-boot setup for TFTP:
```
setenv bringup 'tftp 0x40480000 imx8mn-player-4core.bin && dcache off && icache off && go 0x40480000'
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


## Multi-core results (2026-11-30)

Load (time / audio duration) for each patch split across N cores, 10 s of audio. The checksums are the
same for every N, so splitting doesn't change the output.

| Patch | 1 core | 2 cores SGI | 3 cores SGI | 4 cores SGI | 2 cores poll | 3 cores poll | 4 cores poll |
|---|---|---|---|---|---|---|---|
| Djembe4verb (16 modules) | 17.7% | 14.3% | 12.5% | 12.9% | 10.4% | 9.5% | 9.7% |
| Braids-Quad (5) | 8.0% | 8.7% | 9.4% | 8.8% | 4.9% | 5.8% | 6.4% |
| EnOscPoly4 (10) | 52.3% | 30.6% | 30.0% | 20.6% | 26.7% | 26.8% | 17.3% |
| Befaco4msPlayground (12) | 29.8% | 18.8% | 14.9% | 15.6% | 14.4% | 13.0% | 14.1% |

- Every sample, core 0 signals the other cores twice and waits for them. With SGIs (as on MP1/MP2) that
  costs about 1 us per sample with 2 cores and 1.5 us with 4: 5-7% of the 20.8 us a sample has at
  48 kHz. Polling cuts it to about 0.2-0.5 us. Braids-Quad (four light modules) is slower split across
  cores with SGIs than on one core.
- A patch can't be split finer than its modules. EnOscPoly4 has four heavy modules (EnOsc), so 3 cores
  are no better than 2. In Befaco4msPlayground one module is 44% of the patch, so it's no better on 4
  cores than on 3.
- The balancer measures the modules on core 0, one at a time. It doesn't see what they cost when the cores
  run together (shared L2, cables between cores).
- Not modelled: the audio DMA interrupt, parameter and MIDI handling, and the GUI on an aux core (MP1/MP2
  run it on core 1, between SGIs). Polling cores can't run anything else.


## SD card test (imx8mn-sdtest.bin)

`imx8mn-sdtest` tests the uSDHC SD card driver (`mdrivlib/target/imx8mn_ca53/drivers/sdcard.hh`) on the EVK's
microSD slot, then mounts the card's first FAT partition with FatFS through the firmware's `SDCardOps`, as
the MetaModule does. It's built with the player:
```
cmake --build build --target imx8mn-sdtest
```
and loaded the same way (`tftp 0x40480000 imx8mn-sdtest.bin && dcache off && icache off && go 0x40480000`).

It prints the card's info and partitions, times reads, and checks that DMA, bounce-buffer and single-block
reads of the same blocks match. It writes test patterns to 8MB of blocks that no partition uses
(64MB after the last partition), checks them, then writes back what was there. It lists the FAT
partition's root directory and reads its largest file, printing the CRC32: U-Boot's
`fatload mmc 1:1 0x50000000 <file>; crc32 0x50000000 ${filesize}` should give the same.
`-DSDTEST_WRITE=ON` also writes, reads back and deletes a file `sdtest.bin` on the FAT partition (not run
yet: the EVK's card is its Linux boot card).

The EVK's board setup (pins, card detect on GPIO1_IO15, card power on GPIO2_IO19) is in
`engine_include/conf/sdcard_conf.hh`.

Results (2026-11-30), 16GB SDHC card (the EVK's Linux card), high speed, 4-bit at 50 MHz:

| | MB/s |
|---|---|
| Read, 1MB transfers | 22.9 |
| Read, 64kB | 20.7 |
| Read, 4kB | 10.8 |
| Read, 512 bytes | 2.3 |
| Write, 1MB transfers | 21.7 |
| Write, 4kB | 3.5-4.6 |
| Write, 512 bytes | 0.55-0.8 |
| FatFS read of a 35MB file, 1MB `f_read`s | 10.0 |

- Card initialization takes 41 ms (including a 20 ms power cycle).
- FatFS reads at most one cluster per transfer, and the EVK card's FAT16 boot partition has 4kB clusters,
  so it gets the 4kB rate. A FAT32/exFAT partition with 32kB+ clusters should be close to the 64kB rate
  (not measured).
- U-Boot reads the same card at 90 MiB/s: it uses UHS-I (1.8V signalling, SDR104). The driver doesn't do
  UHS yet.


## Audio test (imx8mn-audiotest.bin)

SAI5 in TDM (8 slots out, 6 in, 32-bit slots, 48 kHz) with SDMA double buffers, using
`mdrivlib/target/imx8mn_ca53/drivers/sai_tdm.hh`, for a PCM3168 codec board on the EVK's 40-pin header J1003
(3.3V signals). The same frame format as MetaModule MP1.

| J1003 pin | i.MX pad, as | Codec |
|---|---|---|
| 21 | ECSPI2_MISO -> SAI5_MCLK | MCLK (12.288 MHz) |
| 36 | SAI5_RXD2 -> SAI5_TX_BCLK | BCLK (12.288 MHz) |
| 37 | SAI5_RXD1 -> SAI5_TX_SYNC | LRCLK (48 kHz, 1-bit pulse) |
| 35 | SAI5_RXD3 -> SAI5_TX_DATA0 | DAC data in |
| 38 | SAI5_RXD0 -> SAI5_RX_DATA0 | ADC data out |
| 3 / 5 | I2C3 SDA / SCL (3.3V side of the EVK's level shifter, 10k pull-ups) | SDA / SCL |
| 39 | GND | GND |
| 40 | SAI5_RXC -> GPIO3_IO20 | RST (active low) |

It holds the codec in reset until MCLK runs (the PCM3168 doesn't answer on I2C while in reset), scans I2C3,
and sets up a PCM3168 at 0x44-0x47 (as MP1 does). Then outputs 1-6 = inputs 1-6, and outputs
7/8 are 440 Hz / 1 kHz sines at -6 dBFS. Every second it prints blocks per second (1500 for 32-frame blocks),
late callbacks, SAI FIFO errors, the callback's time and the inputs' peak levels. Seconds 4-7 test
overruns: the callback is made to take 550 us longer every block, then 2 ms longer once, then 800 us longer
every block for a second.

With no codec on I2C it runs a loopback test instead: jumper pin 35 to pin 38, and it checks that each slot
comes back on its own channel, frame after frame.

Results (2026-11-30), with the loopback jumper: TX and RX bit clocks 12.288 MHz, 1500 blocks/s. All 480287 frames in 10 s came back right (each slot on its own channel, in order), 65 frames
(1.35 ms: two blocks and a frame) after they were sent. One SAI FIFO error at start (the TX FIFO is empty
before the first DMA request).

With the PCM3168 board (2026-11-30): the codec answers at 0x45 and its registers read back as set
(0x40-0x42: c1 06 00, 0x50-0x51: 01 06). 1500 blocks/s, callback ~5 us. Inputs with nothing
connected peak at -56 to -78 dBFS. Checked by ear: the sines play on outputs 7 and 8, and inputs pass through
to outputs.

Overruns (with the codec): +550 us per block (a 555 us callback, 83% of a block) gives no errors. 2 ms once: 1
late block, 5 SAI FIFO errors, then clean. +800 us every block for a second: 616 late blocks and 1229 SAI errors
in that second, then clean from the next second (1500 blocks/s, no errors). Whether each input slot still
lands on its own channel after an overrun isn't checked yet (that needs the loopback jumper).


## Live results (2026-11-30)

Each image runs the benchmark (10 s of audio per patch, as fast as it can) and then plays each patch live on the
codec for 10 s. `PLAYER_PATCHES="MorphingDrone;Orcas_Heart_Octo_Djembe;Wonky bass;Wooden Groove"`, DDR self-refresh
off (see below). Benchmark load = time / audio time; live load = time in the audio interrupt / block time
(667 us), average (max).

| Image | MorphingDrone | Orcas_Heart_Octo_Djembe | Wonky bass | Wooden Groove |
|---|---|---|---|---|
| 1 core | 21.3 / 22.7 (24.4) | 28.6 / 30.2 (40.8) | 39.1 / 40.8 (42.2) | 29.6 / 30.9 (34.4) |
| 2 cores, SGI | 18.8 / 19.6 (20.4) | 20.5 / 21.2 (29.2) | 23.4 / 24.5 (25.1) | 21.5 / 22.3 (25.0) |
| 3 cores, SGI | 15.6 / 16.4 (17.2) | 17.2 / 18.2 (24.1) | 20.6 / 21.6 (22.7) | 17.3 / 18.2 (20.1) |
| 4 cores, SGI | 14.1 / 14.9 (15.5) | 15.4 / 16.2 (23.3) | 18.1 / 18.9 (19.4) | 17.9 / 18.8 (20.1) |
| 2 cores, poll | 14.6 / 15.6 (16.4) | 17.0 / 17.9 (25.2) | 20.9 / 22.3 (22.8) | 18.7 / 19.5 (22.1) |
| 3 cores, poll | 11.7 / 12.5 (13.2) | 14.5 / 15.5 (20.9) | 16.4 / 17.2 (18.2) | 14.9 / 15.7 (17.1) |
| 4 cores, poll | 11.0 / 11.8 (12.4) | 13.6 / 14.3 (21.4) | 15.1 / 15.9 (16.4) | 14.2 / 15.0 (16.0) |

(benchmark % / live average % (live max %))

- Live is 0.7-1.7 points above the benchmark: the callback's own work (6 inputs and 8 outputs per frame, sample
  conversion, cache maintenance) and real input signals instead of silence.
- No late blocks in any run. The 1-core image had 2 SAI FIFO errors in 10 s of Orcas_Heart_Octo_Djembe (at a
  40.8% peak, far from the deadline): not explained yet.
- The audio test shows the callback can take at least 83% of a block (555 us) without errors.

**DDR self-refresh.** U-Boot/TF-A leave the DDR controller's self-refresh on (PWRCTL.selfref_en, entered after
~2.5 us without traffic). In real time the DDR is idle for most of each block, and the self-refresh exits cost
up to 5 points of load: MorphingDrone on 4 polling cores was 19.0% live with it on, 14.1% with it off; Wonky
bass 21.7% -> 16.2%. The benchmark is affected less (MorphingDrone 13.2% -> 11.0%). The player turns it off
(`Platform::set_ddr_self_refresh(false)`). The earlier benchmark tables (above) were run with it on.

**Crash.** One run of the 1-core image crashed while loading a patch (an undefined instruction in valid
module code), and the next run, of the 2-core SGI image, hung. Not seen again in many runs since. The images are
copied to the TFTP folder by every build, so a build during a TFTP download could have loaded a mixed image,
which would look like this.

## All 11 patches (2026-11-30)

Live load, average (max) % of a block, DDR self-refresh off. Every run: no late blocks, no SAI FIFO errors.

| Patch | 1 core | 2 SGI | 3 SGI | 4 SGI | 2 poll | 3 poll | 4 poll |
|---|---|---|---|---|---|---|---|
| Befaco4msPlayground | 28.1 (28.8) | 21.0 (21.6) | 16.4 (16.8) | 17.4 (17.6) | 17.4 (18.2) | 14.3 (14.6) | 15.3 (15.6) |
| Djembe4verb | 16.4 (18.0) | 15.6 (16.1) | 13.9 (14.5) | 13.0 (13.8) | 11.4 (11.9) | 10.6 (11.2) | 10.5 (10.8) |
| DualEnvEnosc | 25.8 (26.2) | 21.3 (21.7) | 20.9 (21.1) | 21.5 (21.8) | 17.3 (17.6) | 17.7 (18.1) | 18.9 (19.4) |
| EnOscPoly4 | 50.0 (50.8) | 31.7 (32.1) | 31.8 (32.1) | 22.0 (22.3) | 28.5 (29.1) | 28.9 (29.2) | 18.7 (19.1) |
| Karpeggiator | 55.8 (59.0) | 31.7 (32.9) | 25.2 (26.1) | 20.8 (21.8) | 29.6 (31.1) | 21.8 (23.5) | 18.5 (19.3) |
| MorphingDrone | 22.8 (24.4) | 18.9 (19.7) | 16.2 (16.9) | 14.9 (15.4) | 15.2 (15.9) | 12.4 (13.2) | 11.0 (11.8) |
| Orcas_Heart_Octo_Djembe | 29.9 (41.2) | 21.8 (29.0) | 17.4 (24.3) | 16.7 (20.8) | 18.0 (22.9) | 15.3 (21.1) | 14.6 (19.6) |
| Oscillator Wash | 24.4 (24.8) | 19.9 (20.3) | 15.8 (16.1) | 16.3 (16.6) | 16.2 (16.5) | 12.3 (12.6) | 12.8 (13.1) |
| Thunderbanshee | 29.7 (34.0) | 24.9 (28.7) | 22.8 (26.3) | 21.5 (25.0) | 23.7 (27.5) | 19.0 (22.6) | 18.2 (21.5) |
| Wonky bass | 41.0 (42.6) | 24.5 (25.2) | 21.5 (22.6) | 18.5 (19.2) | 21.6 (22.6) | 17.9 (18.9) | 16.1 (16.5) |
| Wooden Groove | 30.4 (33.5) | 22.8 (25.0) | 18.3 (20.2) | 18.8 (20.1) | 19.5 (22.0) | 15.7 (17.5) | 16.4 (17.5) |

Benchmark load (10 s of audio, as fast as it runs), same images:

| Patch | 1 core | 2 SGI | 3 SGI | 4 SGI | 2 poll | 3 poll | 4 poll |
|---|---|---|---|---|---|---|---|
| Befaco4msPlayground | 26.8 | 19.7 | 15.2 | 15.7 | 16.0 | 13.1 | 13.8 |
| Djembe4verb | 15.2 | 14.4 | 12.7 | 11.7 | 10.0 | 9.3 | 9.2 |
| DualEnvEnosc | 24.7 | 20.2 | 19.9 | 20.4 | 16.3 | 16.6 | 17.8 |
| EnOscPoly4 | 48.0 | 29.9 | 30.1 | 20.2 | 26.9 | 27.2 | 17.0 |
| Karpeggiator | 53.9 | 30.8 | 24.4 | 19.9 | 28.4 | 21.1 | 17.8 |
| MorphingDrone | 21.6 | 18.1 | 15.5 | 14.2 | 14.2 | 11.7 | 10.2 |
| Orcas_Heart_Octo_Djembe | 28.1 | 20.7 | 16.6 | 15.7 | 16.8 | 14.3 | 13.4 |
| Oscillator Wash | 23.1 | 19.1 | 15.0 | 15.4 | 15.3 | 11.6 | 12.1 |
| Thunderbanshee | 28.4 | 24.1 | 22.0 | 20.7 | 22.8 | 18.3 | 17.4 |
| Wonky bass | 39.5 | 23.3 | 20.6 | 17.7 | 20.5 | 17.2 | 15.2 |
| Wooden Groove | 29.4 | 22.0 | 17.5 | 18.0 | 18.6 | 14.8 | 15.6 |

## Patches on the SD card (2026-11-30)

The player mounts the SD card and finds the patches with the firmware's own code (`sd_patches.cc`): `FatFileIO`
on `SDCardOps` (`src/fs/fatfs/`), then `PatchFileIO::add_directory`, as the MetaModule scans a volume. That means
the `.yml` files that have a `patch_name` in their first 64 bytes, in the root of the card's FAT partition and
in folders one level down. They play in the order found: the root's first, then each folder's, each sorted by
patch name. With no card, no FAT partition, or no patches on it, the player plays the built-in ones instead.
Either way, it uses all the patches it finds, and all of them stay loaded.

The SD card driver does DMA, so its cache maintenance must be real: `engine_include/drivers/cache.hh` forwards
to mdrivlib's, ahead of the simulator's no-op stub.

To put patches on the card from U-Boot (the EVK's card: `mmc 1`, FAT partition 1), with them in the TFTP
directory (quote names with spaces):
```
fatmkdir mmc 1:1 patches
tftp 0x50000000 Djembe4verb.yml && fatwrite mmc 1:1 0x50000000 "patches/Djembe4verb.yml" ${filesize}
```
The card now has all 24 patches from `patches/default/` (everything but `settings.yml`) in `/patches`: 270 kB,
mounted, found and read in 317 ms. All 24 load, and all play live on 1 core and on 4 polling cores with no late
blocks and no SAI errors. The 11 also built in measure the same as from the image (to within 0.5 points).

Live load, avg (max) %, and the benchmark's load:

| Patch | 1 core | bench | 4 cores (poll) | bench |
|---|---|---|---|---|
| Befaco4msPlayground | 26.9 (27.6) | 26.1 | 14.9 (15.2) | 13.6 |
| Braids-Quad | 6.7 (7.5) | 5.7 | 7.2 (7.6) | 6.1 |
| Djembe4verb | 16.7 (18.2) | 15.4 | 10.3 (11.0) | 9.1 |
| DualEnvEnosc | 25.7 (26.2) | 24.7 | 18.9 (19.3) | 17.8 |
| EnOsc_8_step_seq | 29.7 (30.2) | 28.3 | 19.5 (19.8) | 18.1 |
| EnOsc_step_seq | 51.2 (53.5) | 48.9 | 32.0 (33.8) | 30.6 |
| EnOscPoly4 | 50.1 (50.9) | 48.0 | 18.8 (19.2) | 17.1 |
| Ensemble Wash | 51.4 (52.5) | 50.3 | 22.9 (23.7) | 22.0 |
| Karpeggiator | 54.7 (57.3) | 53.5 | 18.8 (19.7) | 18.0 |
| KarplusStereo | 20.4 (22.3) | 19.2 | 11.0 (12.0) | 9.9 |
| MIDI_Poly4 | 51.7 (52.4) | 50.1 | 18.5 (18.9) | 17.3 |
| MorphingDrone | 22.8 (24.2) | 21.3 | 11.6 (12.1) | 10.6 |
| Orcas_Heart_Octo_Djembe | 29.7 (39.9) | 28.7 | 13.8 (19.0) | 12.9 |
| Oscillator Wash | 24.9 (25.2) | 24.0 | 12.3 (12.6) | 11.5 |
| PlaygroundBefaco | 35.2 (36.7) | 34.0 | 15.7 (16.0) | 14.6 |
| QuadDrum | 8.4 (8.6) | 5.0 | 8.6 (9.0) | 6.2 |
| SlothDrone | 32.4 (40.0) | 30.8 | 19.4 (22.3) | 18.5 |
| SpringsintoCaves | 19.0 (25.5) | 18.4 | 17.0 (19.9) | 16.1 |
| Thunderbanshee | 29.2 (33.5) | 28.0 | 18.6 (22.2) | 17.6 |
| UntwistedBraid | 7.4 (8.2) | 6.0 | 7.9 (8.3) | 6.4 |
| WanderVoices | 21.5 (22.6) | 20.4 | 12.6 (13.1) | 11.6 |
| West Coast FM Madness | 34.4 (42.9) | 32.5 | 19.4 (25.6) | 17.5 |
| Wonky bass | 40.5 (41.9) | 39.7 | 16.2 (16.8) | 15.4 |
| Wooden Groove | 31.1 (34.1) | 29.1 | 16.7 (17.7) | 15.7 |

EnOsc_step_seq is the heaviest on 4 cores, at 32%: one module takes 29% of its time, and a module can't be
split across cores. The small patches (Braids-Quad, QuadDrum, UntwistedBraid: 4-6 modules) cost about as much on
4 cores as on 1: the cost of signalling the other cores every sample is about the same as the work.

## Plugins (2026-11-30)

The player loads MP2's plugins (`.mm2plugin`, AArch64) from the SD card with the firmware's own loader, as MP2
does (`plugins.cc`). It looks where the MetaModule looks: `/metamodule-plugins`, `/user-plugins` and the root of
the card's FAT partition. For each plugin file:
- `PluginLoadUntar` (`src/dynload/untar_contents.hh`) unpacks it: the `.so` and json files into buffers, the
  rest onto a 60MB RAM disk (MP1's size).
- `DynLoader` (`src/dynload/dynloader.hh`) loads the `.so` and relocates it against the player's table of the
  symbols plugins can use.
- The SDK version is checked, `init()` registers the plugin's modules, and its metadata is registered.

This is `PluginFileLoader`'s sequence without its state machine (its messages to the core with the
filesystems) and without its abort rescue: a plugin that crashes in `init()` crashes the player.

**Symbol table.** As on MP2 (`cmake/mp2.cmake`), the addresses of the SDK's API symbols
(`metamodule-plugin-sdk/api-symbols-mp2.txt`) go in a `.symlist` section after linking, with the same scripts
(`flashing/find_syms.py` and `zero-term.py`). All 1907 API symbols are in every image. To get there, the player now has:
- `keep-symbols.cc` in `vcv_plugin_export`, and MP2's `KEEP` rules in `linker.ld`, so `--gc-sections` keeps
  what plugins use and the player doesn't. The rules go before `*(.text*)`, because the first pattern that
  matches an input section places it.
- The real nanovg (with stb_image), in place of the headless build's partial stub. Its GUI-side functions
  (pixel-buffer contexts, fontstash) are stubs in `plugin_host.cc`, since the player never draws.
- The rest of `dirent.h`, as stubs in `system.cc`.

**Firmware changes for the A53 (`CORE_CA53`):**
- `src/dynload/dynloader.hh` invalidates the instruction cache the AArch64 way (`ic ialluis`: all cores), as
  MP2 does, and includes the hardware-semaphore headers only for MP1.
- `vcv_plugin/export/src/keep-symbols.cc` doesn't keep MP1's exidx lookup.

`engine_include/` forwards `dynload/dynloader.hh`, `ld.h` and `conf/plugin_file_conf.hh` (`.mm2plugin`) ahead of
the simulator's stubs and MP1's conf.

**Module test.** With plugins loaded, the player runs each of their modules on its own in a patch: its first 6
inputs and 8 outputs on the panel's jacks, for 1 s of silence in. It prints each one's load over an empty
patch's (0.19% on 4 cores). Then it makes "PluginMix" out of the modules at 10% or less: the most expensive of
each plugin, then the next most expensive, up to 50% in all. PluginMix is benchmarked and played live with the
other patches, so plugin modules also run on the aux cores.

**Results.** On the card: Fundamental, Bogaudio, Venom, CountModula, RebelTech and kocmoc, all built with
SDK 2.4. All 6 load, in 7.4 s in all, and register 357 modules. Their other files fill 42 of the RAM disk's
59 MB.

| Plugin | File | Code | Modules | Files on the RAM disk | Load time |
|---|---|---|---|---|---|
| Bogaudio | 13046 kB | 3319 kB | 106 | 297 | 1563 ms |
| CountModula | 22756 kB | 6323 kB | 126 | 326 | 2813 ms |
| Fundamental | 3483 kB | 1130 kB | 39 | 175 | 444 ms |
| RebelTech | 1542 kB | 347 kB | 6 | 40 | 176 ms |
| Venom | 20371 kB | 2867 kB | 69 | 645 | 2303 ms |
| kocmoc | 992 kB | 395 kB | 11 | 22 | 132 ms |

All 357 modules load and run, on 1, 2 and 4 cores. The most expensive alone, on 4 cores (polling): Venom
Oscillator 24.5%, Venom VCOUnit 16.3%, Bogaudio PEQ14 14.9%, Venom WaveFolder 14.3%, Venom XM_OP 14.0%.
PluginMix is 8 modules from all 6 plugins: Bogaudio FFB and EightFO, kocmoc DIOD and LADR, Venom WaveMultiplier,
Fundamental Delay, CountModula HyperManiacalLFO, RebelTech Tonic. (The last pick depends on the measurements: on
2 cores it was Bogaudio EQS instead of EightFO.) Live, with no late blocks or SAI errors:

| PluginMix | Benchmark | Live avg (max) |
|---|---|---|
| 1 core | 47.2% | 49.1% (50.5%) |
| 2 cores (SGI): 3 and 5 modules | 34.6% | 38.7% (39.0%) |
| 4 cores (poll): 2 modules each | 23.6% | 25.5% (25.8%) |

The 24 patches on the card play as before with the plugins loaded.

**Not done yet:**
- **Plugins' own files at runtime:** plugins can't read their files from the RAM disk while running. The player
  has no file syscalls (the firmware's `src/fs/syscall`), so `fopen()` fails. A plugin that loads samples or
  wavetables when a module is created gets none.
- **A53 errata:** the SDK builds MP2 plugins with `-mcpu=cortex-a35` and without the Cortex-A53 errata
  workarounds that the player itself is built with (`-mfix-cortex-a53-835769`, linker
  `--fix-cortex-a53-843419`). The i.MX8MN's A53 is r0p4, which has both errata. They're rare, but a Pro plugin
  build should add them. They're harmless on the A35.
- **Abort rescue:** `PluginFileLoader`'s rescue from a crash in `init()`.
- **Unloading:** the player never unloads a plugin.

## Cortex-M7 (2026-11-30)

The player bundles firmware for the M7 and starts it at boot, as MP2's A35 does its M33 (`cmake/mp2.cmake`,
`src/core_a35/copro.hh`):
- **Build:** `core_m7/` is its own CMake project (the `arm-none-eabi` toolchain), built as an ExternalProject of
  this one. It uses NXP's startup and `SystemInit()`, unmodified, vendored in `lib/cmsis-device/imx8mn6` with
  the M7 device headers (see its `README-METAMODULE`). It runs from the TCMs (`core_m7/m7.ld`): code in the
  128K ITCM from address 0, data in the 128K DTCM. Its image (`main_m7.bin`) is the ITCM's contents.
- **Embed:** `m7_firmware.S` embeds the image in every player image.
- **Load and start:** `m7.cc` does it with mdrivlib's `CoproController`
  (`target/imx8mn_ca53/drivers/copro_control.hh`, same interface as stm32mp2's).
  1. TF-A holds the M7 in reset.
  2. The A53 copies the image to the ITCM (0x007E0000 to the A53s).
  3. TF-A releases the M7.
  4. The A53 waits for the boot breadcrumbs, as on MP2.

**The M7's reset goes through TF-A.** The SRC (`M7RCR`) is secure-only, and a non-secure write is an SError.
So the A53 uses TF-A's SiP service for the M7 (`0xC2000005`: 0 start, 1 started, 2 stop), as Linux's
`imx_rproc` and U-Boot's `bootaux` do.

**The A53s can't read the TCMs while the M7 runs.** They can read and write them while it's held in reset (the
image reads back exactly). Once it runs, every A53 read of either TCM returns the same stale word. It happens
even with the M7 asleep in `WFI`, so it isn't contention. The word is the image's `.fini_array` entry (0x469),
perhaps the last one the M7 read; the cause is unknown. OpenOCD sees the same. So what the A53s and the M7 share is in DDR (`core_m7/m7_shared.hh`):
- It's in the A53s' non-cacheable `.noncachable` section.
- The M7 sees it at the same address, also uncached (its default memory map makes 0x40000000-0x5FFFFFFF Device
  memory).
- Before starting the M7, the A53 writes the block's address in a reserved word of its vector table (word 10).

The breadcrumbs, a heartbeat and the M7's cycle count are in it.

**Clocks (set by the A53, before starting the M7).** As NXP's EVK examples do (`clock_config.c`), but from the
A53, which owns the PLLs (NXP's M7 code also re-initializes the audio PLLs, which the player uses):
- the M7 on SYSTEM_PLL3 at 600 MHz (U-Boot starts that PLL, the boot ROM doesn't; the A53 starts it if it's
  bypassed);
- UART4 on SYSTEM_PLL1 / 10 (80 MHz);
- the clock gates of UART4 and the MU.

The A53 tells the M7 its clock through the shared memory.

**The M7's firmware** (`core_m7/main.cc`) sets the MPU as NXP's examples do (`BOARD_InitMemory()`): the
bottom 1 GB (the peripherals) Device memory, and the TCMs and DDR Normal non-cacheable. The default memory map
would make the peripherals (0x20000000-0x3FFFFFFF to the M7) cacheable Normal memory. The M7 doesn't use its
caches: it runs from the TCMs.

**Console.** UART4, 115200 8N1 (`core_m7/console.cc`), on the EVK's second USB serial port: the M7 sets its pins
(as NXP's `pin_mux.c` does) and the UART, and `printf()` goes there. It prints a banner, then its uptime and
message count every second.

**Messages.** The MU (`core_m7/mu.hh`): the A53 side is at 0x30AA0000 (GIC SPI 88, as in Linux's device tree:
the A53 header only has the M7 side), the M7 side is at 0x30AB0000 (NVIC 97). Channel 0 carries one 32-bit word
at a time each way, and each side gets an interrupt when one arrives. `M7::send()` sends, `M7::set_receiver()`
takes what comes back (in the A53's MU interrupt, priority 2, below the SAI's DMA). The M7 answers each message
with the word + 1, in its interrupt.

**Results.**
- **Start:** the M7 reaches its reset handler and `main()` within 1 us of being released, and runs at 600.0 MHz
  (its cycle counter against the A53s' timer).
- **Messages:** at boot the player sends 10000 messages, each after the answer to the last. All 10000 are answered
  correctly. The round trip is 1.57 us on average, 2.9-3.3 us at most, on the 1-core, 4-core and 4-core
  (polling) images.
- **Console:** the M7's console prints on UART4.
- **Audio:** with the M7 running at 600 MHz, all 25 patches on 4 cores (polling) measure the same as without it,
  within 0.5 points, with no late blocks or SAI errors.

**Next:** what MP2's M33 does: the controls, USB and the filesystems.
