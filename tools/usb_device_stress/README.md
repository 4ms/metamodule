# USB device stress test

Exercises the MetaModule's USB device side (the module plugged into a computer)
while the module is busy with something else, e.g. inserting an SD card full of
patches or sending a large patch over WiFi. Written to test the OTG DMA change
on the `usb-dma-mode` branch: run it on that build and on `main`, and compare.

`usb_device_stress.py` runs on the computer (macOS or Linux, standard library
only) and tests, all at once:

- **Developer Mode drive** (USB mass storage, bulk IN/OUT): writes a file of
  pseudo-random data, reads it back past the computer's cache, checks every
  byte, and prints the MB/s each way.
- **USB console** (CDC, `--console`): sends `status` every 0.5 s and checks each
  is answered; logs everything the console prints (`--log`) and shows lines that
  look like errors as they arrive.
- **USB MIDI** (`--midi`): sends numbered Control Change messages at a steady
  rate (`--midi-rate`, default 1000/s) and checks each comes back once, in
  order, and the round-trip latency (mean / 99th percentile / max). Anything
  else is sorted into:
  - lost: no echo within 2 s;
  - late: echoed after more than 2 s (it was counted lost, and is taken back
    off the lost count in the totals);
  - duplicate: echoed again after its first echo, with how many messages back
    it was;
  - unknown: never sent, i.e. corrupted;
  - out of order.

Every line is timestamped. Ctrl-C prints a summary; the exit code is 1 if
anything failed.

## Setup

1. On the module: Settings > Prefs > USB > Developer Mode: on. Connect the USB
   jack to the computer. The drive mounts as `DEV_MM`.
2. For `--midi`, build the echo plugin (needs the ARM toolchain the SDK asks for):

   ```
   cd metamodule-plugin-sdk/tests/midi-echo-test
   cmake -B build -G Ninja
   cmake --build build
   ```

   This makes `build/plugin/UsbStress.mmplugin`. Copy it and `usb-midi-echo.yml`
   to `DEV_MM` and eject the drive: the module installs the plugin and plays the
   patch. Then mount the drive again on the computer. Don't have any other
   patch playing: the test's CC messages would reach it.

   The patch holds one module, USB MIDI Echo, which sends every MIDI message it
   receives straight back out over USB. Its LED is lit while messages arrive.

## Running

```
tools/usb_device_stress/usb_device_stress.py --console auto --midi --log console.log
```

Then, while it runs, insert the SD card, send the patch over WiFi, and so on.

- `--size MB` sets the test file size (default 4, at most 7: the drive is 16 MB).
- `--no-drive` tests only the console and/or MIDI, and prints a line every
  `--report` seconds.
- `--midi NAME` picks the MIDI port by name if `MetaModule` matches more than
  one (Linux: the ALSA card name, or a `/dev/snd/midiC*D*` path).
- `--iterations N` stops after N drive passes (or N report lines).

A read faster than 60 MB/s is marked `(read cached?)`: USB 2.0 can't do that,
so it came from the computer's cache, not the module.

## What it goes through on the module

- Drive: OTG bulk endpoints in the M4's interrupt; the drive is a RAM disk in
  DDR that the M4 copies to and from.
- Console: CDC bulk endpoints; `status` is answered by the A7.
- MIDI: USB OUT (M4 interrupt) -> M4 queue -> one message per audio frame to
  the A7 -> the echo module -> one message per audio frame back to the M4 ->
  M4 TX FIFO -> USB IN. The latency includes the audio block, so it is a few
  ms; what matters is that nothing is lost.
