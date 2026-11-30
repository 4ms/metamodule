# i.MX8MN A53 bring-up test

Test for the MetaModule Pro port to the i.MX8M Nano, on the 8MNANOLPD4-EVK. Uses mdrivlib's
`target/imx8mn_ca53` (branch `imx8mn`).

It checks:
- boot to EL1 (from EL2, under NXP's TF-A BL31), MMU and caches on, C++ static constructors
- console on UART2 (the EVK's A53 debug port accessed via the on-board UART-USB with the micro-USB connector)
- GICv3: each core's physical timer interrupt (a PPI, 100 Hz) and SGIs from core 0
- PSCI CPU_ON: cores 1-3 start, each with its own stack
- all 4 cores run the same busy loop at the same time, and should take the same time
- CPU clock: raises VDD_ARM to 1.00V on the PCA9450 PMIC (I2C1), then sets the ARM PLL to 1.5 GHz
  (U-Boot leaves 0.85V and 1.2 GHz). These are Linux's operating points for this part (1.2 GHz at 0.85V,
  1.4 GHz at 0.95V, 1.5 GHz at 1.00V). The clock is measured with the PMU cycle counter.

## Build

Configure:
```
cmake --fresh -B build 
```

Or, if you are going to use tftp, then configure like this (fill in your own tftp dir)

```
cmake --fresh -B build -DTFTP_DIR=/private/tftpboot
```

Build:
```
cmake --build build
```

Output: `build/imx8mn-bringup.elf` (for JTAG) and `build/imx8mn-bringup.bin` (for U-Boot).
Both are linked to run at 0x40480000.


## Run

Connect a micro-USB cable from the EVK to your computer and open a serial console to one of the serial
ports on that USB port. For me, it's the second one (I presume the first is for the M7 console?).

Then boot the EVK and stop U-Boot at its prompt by pressing a key during the autoboot countdown.

This boots NXP's normal image (SPL, BL31, U-Boot) from eMMC or SD. That trains the DDR, sets up
UART2 at 115200, and leaves BL31 running so we can use PSCI (to launch other cores).

**Reset the board between runs.** Once cores 1-3 have started, PSCI CPU_ON reports them as already on.

### Load with U-Boot (no debugger)

First, get `imx8mn-bringup.bin` into DDR at 0x40480000 from the U-Boot prompt. There are three ways:

#### TFTP
On a Mac, turn on the built-in TFTP server like:
```
sudo launchctl load -w /System/Library/LaunchDaemons/tftp.plist
sudo chown $(whoami) /private/tftpboot
```

TODO: linux/windows setup.

Set up U-Boot once:
```
setenv autoload no; dhcp                 # or: setenv ipaddr <free address>; setenv netmask 255.255.255.0
setenv serverip <the Mac's address>
setenv bringup 'tftp 0x40480000 imx8mn-bringup.bin && dcache off && icache off && go 0x40480000'
saveenv
```

Then from the u-boot prompt, run this command:
```
run bringup
```

#### YMODEM

Your terminal program needs to be able to handle y-modem. See your terminal docs for how to use this.

From the u-boot prompt, run:

```
loady 0x40480000
```

Then follow your terminal program's instructions for sending a file over ymodem

Then run this:
```
dcache off; icache off
go 0x40480000
```

#### SD Card

Insert the EVK's SD card into your computer and copy `imx8mn-bringup.bin` to the SD card.

Then insert it back into the EVK.

From the u-boot prompt, run:

```
fatload mmc 1:1 0x40480000 imx8mn-bringup.bin
dcache off; icache off
go 0x40480000
```


### With a debugger (OpenOCD)

Use OpenOCD with a J-Link (or any JTAG adapter) as the probe. It can halt
U-Boot at its prompt, so it can load and start the program itself, with no U-Boot commands:

In one terminal run:
```
openocd -f interface/jlink.cfg -c "transport select jtag; adapter speed 4000" -f target/imx8m.cfg
```

In another terminal run:
```
aarch64-none-elf-gdb build/imx8mn-bringup.elf
(gdb) target extended-remote :3333
(gdb) monitor halt
(gdb) load
(gdb) continue
```

The core is halted in U-Boot at EL2 with its MMU and caches on.
`load` sets the PC to our program's `_Reset`, which cleans the caches and turns
EL2's MMU off before it uses memory (`boot/el2.S`).

You can also attach to the program after starting it from U-Boot (skip `load`). Halting and resuming
core 0 at EL1 doesn't disturb it: the timers and SGIs keep counting. OpenOCD's telnet port (4444)
takes commands such as `halt`, `reg pc`, `mdw <addr> <count>` and `resume`.


### SEGGER GDB 

SEGGER's own GDB server (V9.66) doesn't work with a J-Link Ultra V4: its log says the probe "uses an
old firmware module V0 with known problems / limitations" for ARMv8, and it reads garbage from the core.
It can't halt core 0, and the core then takes a synchronous exception (EC 0) and stops. This happens both
in U-Boot and in this program. OpenOCD only uses the probe as a JTAG adapter, so it isn't affected.

I would assume a different JLink probe might work, but I haven't tried.

## Expected output

```
imx8mn-bringup: entered at EL2

Core 0: EL1, MPIDR 0x80000000, CNTFRQ 8000000 Hz
PSCI version 1.1
GIC: 160 interrupt IDs, ARE on
PMIC: PCA9450 ID 0x31, VDD_SOC 950 mV, VDD_ARM 850 mV
CPU clock: ARM PLL 1200 MHz, cores on PLL, measured 1199 MHz
Now: VDD_ARM 1000 mV, ARM PLL 1500 MHz, measured 1499 MHz
Starting core 1: PSCI CPU_ON returned 0
Core 1: EL1, context_id 0xc0de0001, SP ...
...
Running the same work on all cores...
  core 0: 160003 us     (200000 us at 1.2 GHz)
  core 1: 160003 us     (all about the same)
  ...
  1s: timer ticks 100 100 100 100   SGIs 0 1 1 1
  2s: timer ticks 200 200 200 200   SGIs 0 2 2 2
```

If something fails, the exception handler prints the exception type, ESR, ELR, FAR, LR and SP. The
number after `X` is the type: 3 = synchronous (e.g. a data abort), 4 = SError, 9 = FIQ (shouldn't happen).
