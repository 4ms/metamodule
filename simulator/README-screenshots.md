# Simulator screenshots & headless initial state

The simulator can boot directly into a chosen page with a patch already loaded,
render a few frames, dump the screen to an image file, and exit — all without
manually driving the GUI. This is intended for visual verification of GUI
changes (by a human or by automation/CI) without needing to navigate menus or
worry about the SDL window being obscured by other windows.

## Quick start

The binary can be launched from any working directory — its default resource
paths (`patches/`, `build/assets.uimg`, `../patches/default/`) are resolved
relative to the executable's location when they aren't found relative to the
cwd. The examples below are written as if run from `simulator/`:

```sh
# Build the simulator (assets are produced by the firmware build)
ninja -C build simulator

# Load a patch, jump to the Jacks page, capture, and exit
./build/simulator -p patches/ \
    --patch /test-cable-disp.yml \
    --page jackmap \
    --screenshot /tmp/shot.bmp \
    --screenshot-frames 20

# Capture is written as BMP. Convert to PNG to view (macOS):
sips -s format png /tmp/shot.bmp --out /tmp/shot.png
# ...or cross-platform with ImageMagick:
# convert /tmp/shot.bmp /tmp/shot.png
```

The screen is 320x240. The capture is taken from the last fully-rendered LVGL
framebuffer, so it is unaffected by the SDL window being hidden, minimized, or
covered by other windows.

## Options

These options are added on top of the simulator's normal options
(`-z/--zoom`, `-p/--sdcarddir`, `-f/--flashdir`, `-s/--assets`, etc.):

| Option | Description | Default |
| --- | --- | --- |
| `--patch <file>` | Patch file on the SD-card volume to load on startup, e.g. `/test-cable-disp.yml`. Path is relative to the SD-card root (`-p/--sdcarddir`, default `patches/`). | (none) |
| `--page <name>` | Page to jump to on startup (see table below). | (none) |
| `--screenshot <file>` | Capture the screen to this **BMP** file after rendering, then exit. If omitted, the simulator runs normally. | (none) |
| `--screenshot-frames <N>` | Number of UI update cycles (~`N`×10 ms) to run before capturing. | `120` |
| `--input "<seq>"` | Ordered encoder actions to simulate on startup before capture (see below). | (none) |
| `--screenshot-audio` | Run audio in screenshot mode, so the patch loads and plays (e.g. to test knob set changes or Play). Pick a silent output with `-a`, e.g. a virtual device. | off |
| `--module <N>` | Module index in the loaded patch to open when `--page moduleview` is used. | (none) |

`--patch` and `--page` also work without `--screenshot`: the simulator will load
the patch / jump to the page and then run interactively as usual. This is handy
for jumping straight to the screen you're working on.

### Page names

| `--page` value | Page |
| --- | --- |
| `mainmenu` | Main menu |
| `patchsel` | Patch selector |
| `patchview` | Patch view |
| `moduleview` | Module view |
| `modulelist` | Module list |
| `jackmap` | Jack map (panel in/out mappings) |
| `midimap` | MIDI map |

(Unknown names print a warning and are ignored. Pages are entered with the
loaded patch as their argument, so `patchview` and `jackmap` render the patch
directly. `moduleview` additionally needs a module: pass `--module <index>`
(index into the patch's `module_slugs`; `0` is the hub). Other pages that need
arguments, e.g. `knobmap`, are not supplied anything beyond the patch.)

## Simulating encoder input

`--input` drives the rotary encoder so you can navigate a list and activate an
item, then screenshot the result. It takes a single ordered, space-separated
sequence of tokens (one string, so order is preserved):

| Token | Action |
| --- | --- |
| `cw` | Rotary turn clockwise (focus next item in the group) |
| `ccw` | Rotary turn counter-clockwise (focus previous item) |
| `click` | Rotary press+release (activate the focused item) |
| `back` | Back/aux button press+release |
| `pcw` / `pccw` | Push+turn: hold the rotary button while turning clockwise/counter-clockwise |
| `nav1` ... `nav6`, `play`, `knobset` | Press+release a function button (prox's NAV1-6, PLAY, KNOBSET) |
| `ks1` ... `ks8` | Hold KNOBSET, press+release Button Expander button 1-8, release KNOBSET |
| `ctlcw` / `ctlccw` / `ctlclick` | Turn or press the Control encoder |
| `wait` | Do nothing for 10 UI cycles (about 100ms), e.g. `wait:50` to let a patch finish loading |

Repeat a token with `token:N`, e.g. `cw:3`. Each action runs a few UI cycles
before the next so LVGL processes it.

```sh
# Open the Jacks page, move focus down two items, click it, and capture the
# page it navigates to:
./build/simulator -p patches/ \
    --patch /test-cable-disp.yml \
    --page jackmap \
    --input "cw cw click" \
    --screenshot /tmp/shot.bmp \
    --screenshot-frames 40
```

Focus starts on the first selectable item of the page, so `click` activates it,
`cw click` the second, `cw cw click` the third, and so on. The synthesized
events go through the real input driver, so this exercises the actual
navigation/click code paths. (Key bindings come from `Ui::input_keys()`:
cw=Right, ccw=Left, click=Down, back=Up, function buttons=F1-F8, Control
encoder=`-`/`=`/`0`.)

## Notes & caveats

- **Choosing `--screenshot-frames`.** Labels that are too wide for their column
  use `LV_LABEL_LONG_SCROLL` and start scrolling shortly after the page appears.
  Use a small value (e.g. `20`) to capture text near its start; the default
  `120` lets animations/notifications settle but long names will have scrolled.
- **Output format.** Capture writes BMP (no extra image-library dependency).
  Convert with `sips` (macOS) or ImageMagick `convert` as shown above. The
  agent reading the image needs PNG/JPG, not BMP.
- **Audio is skipped** in screenshot mode, so no audio device is required for a
  capture.
- The capture is the LVGL framebuffer, not the SDL window contents, so other
  windows covering the simulator do not affect the result.

## How it works (for maintainers)

- `lv_port_disp_capture(const char *path)` in `lvgl_drv/lv_sdl_disp.c` saves the
  most recently flushed framebuffer (the driver uses `full_refresh = 1`, so each
  flush holds the whole screen) to a BMP via SDL. Declared in
  `lvgl_drv/lv_port_disp.h`.
- `Ui::load_patch()` and `Ui::goto_page()` (`src/ui.{hh,cc}`) load a patch
  synchronously (the simulator's file storage services requests inline) and jump
  to a page via `PageManager::request_page()` (a thin public wrapper added in the
  firmware's `src/gui/pages/page_manager.hh`).
- The startup/screenshot flow is wired in `src/main.cc`; option parsing is in
  `src/settings.hh`.
