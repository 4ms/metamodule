# prox board configuration

prox is MetaModule Pro's firmware for the NXP i.MX8M Nano (4x Cortex-A53 + Cortex-M7), on the pro p1 hardware
(the same panel, jack board, controls and screen as MP2's `src/pro/conf`). The i.MX8MN is on the 8MNANOLPD4-EVK's
compute SOM, which an adapter board puts in place of the mp257 brainboard (`firmware/imx8mn-bringup/ref/imx8mn-adaptor`,
not in the repo).

p1's signals on the i.MX8MN's pads are in `p1_pins.hh` (from the adapter schematic's pin table); the other headers
here use them.

| Function | p1 | Notes |
|---|---|---|
| Codec (PCM3168, jack board) | SAI3 (MCLK, TXC, TXFS, TXD, RXD), SDMA2 events 4/5 | `codec_sai_conf.hh` |
| Codec, jack sense, FUSB302 | I2C4, on the ECSPI2_MISO/SS0 pads | shared by the A53s and the M7 |
| Control expanders, LED drivers | I2C2 and I2C3 | `i2c_conf.hh` |
| Console | UART2, the adapter's J8 | set up by U-Boot |
| microSD | uSDHC2, 4-bit at 25 MHz, no card detect | `sdcard_conf.hh` |
| Screen | ER-TFT050-10 (ILI9881C), 4-lane MIPI DSI | `screen_conf.hh` |
| DIN MIDI | UART3 | `wifi_midi_uart_conf.hh` |
| ESP32-C6 | UART4, on the ECSPI2_MOSI/SCLK pads | `wifi_midi_uart_conf.hh` |
