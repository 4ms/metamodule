# prox board configuration

prox is MetaModule Pro's firmware for the NXP i.MX8M Nano (4x Cortex-A53 + Cortex-M7), on the pro p1 hardware
(the same panel, jack board, controls and screen as MP2's `src/pro/conf`).

Until the i.MX8MN is wired to the p1 board, these headers describe the **8MNANOLPD4-EVK**:

| Function | EVK | Notes |
|---|---|---|
| Codec (PCM3168 module) | SAI5 on J1003: MCLK pin 21 (ECSPI2_MISO), BCLK 36 (SAI5_RXD2), LRCLK 37 (SAI5_RXD1), DAC data 35 (SAI5_RXD3), ADC data 38 (SAI5_RXD0) | SDMA2 events 8/9 |
| Codec reset | J1003 pin 40: SAI5_RXC pad as GPIO3_IO20 | active low |
| Jacks | codec channel n = jack n (In1-6, Out1-8) | p1's jack board reverses some: `panel_conf.hh` |
| Codec I2C | I2C3, J1003 pins 3 (SDA) / 5 (SCL) | level-shifted to 3.3V on the EVK |
| Console | UART2 (the EVK's USB debug port, first interface) | set up by U-Boot |
| M7 debug console | UART4 (the debug port's second interface) | `src/core_m7/console.cc`, before the drain starts |
| microSD | uSDHC2, CD on GPIO1_IO15, power on GPIO2_IO19 | |

The pro p1 pins that aren't on the EVK (the controls' I2C expanders and their interrupts, the encoders and
buttons wired to GPIOs, the LED drivers, the FUSB302, the headphone amp, DIN MIDI, the ESP32, the DSI panel) are
marked `TODO(p1)`: their i.MX8MN pins aren't assigned yet. The drivers for them are written against these
headers, so only the pins need filling in.

`PROX_EVK` is defined by the `prox-evk` preset (cmake/imx8m.cmake), for where the EVK and p1 differ.
