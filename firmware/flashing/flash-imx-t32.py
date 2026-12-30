#!/usr/bin/env python3
"""Load and run main.bin on the i.MX8M Nano, on p1 with the SOM adapter, with TRACE32 (Lauterbach), through PowerView's
remote API (RCL). Usually run via `make flash-imx-t32`. The jflash-imx.py counterpart, without the console: nothing is
typed at U-Boot, so the console can stay open anywhere.

  1. Attaches to A53 core 0 (SYStem.CPU IMX8MN).
  2. Resets the board, unless --no-reset (U-Boot is at its prompt already):
     - parks the M7 first: after the reset, it starts again at the vectors that the last prox left in its ITCM, which
       point at its firmware in DDR (_M7_REGION). Its firmware would use the SD card, which stalls U-Boot. So its
       firmware is overwritten with loops (M7_PARK_LOOP), and it spins there instead.
     - a watchdog (WDOG1) reset, then waits for U-Boot's bootcmd to run (it's at its prompt then). On p1 the bootcmd
       sets the ENET_TXC pad's mux to 5 (see docs/firmware-prox.md), so this watches that register (BOOTCMD_MARK).
  3. Stops core 0 in U-Boot, cleans the caches, and writes <file> to DDR through the AHB access port (ENAHB:, which
     doesn't go through the caches): about 2 MB/s at 50 MHz.
  4. Checks it: the CRC32 of DDR (Data.SUM) against the file's. --no-verify skips it.
  5. Runs it as U-Boot's `dcache off && icache off && go <addr>` would: the MMU and caches off (SCTLR_ELx), then
     jumps to <addr>.

TRACE32 PowerView (t32marm) must be running with its remote API on (e.g. RCL=NETTCP, PORT=20000 in its config), and the
board on its JTAG (J7). The OpenOCD/J-Link can't be on J7 at the same time. Needs the TRACE32 Python module
(pip install lauterbach-trace32-rcl).
"""
import argparse
import sys
import time
import zlib
from pathlib import Path

import lauterbach.trace32.rcl as t32

LOAD_ADDR = 0x40480000  # _A53_IMAGE (system/linker/memory_prox.ld)
M7_REGION = 0x88000000  # _M7_REGION (system/linker/memory_prox.ld): the M7's firmware
M7_PARK_SIZE = 0x100000  # More than the M7's firmware (its code, from its vectors on)
M7_PARK_LOOP = 0xE7FEE7FE  # Thumb `b .`, twice
WDOG1_WCR = 0x30280000  # Writing 0: software reset (SRS) and WDOG_B asserted (WDA)
BOOTCMD_MARK = 0x30330084  # IOMUXC_SW_MUX_CTL_PAD_ENET_TXC: p1's U-Boot bootcmd sets it to 5 (it's 0 after reset)
BOOTCMD_MARK_VALUE = 5
SCTLR_EL = {1: 'SPR:0x30100', 2: 'SPR:0x34100', 3: 'SPR:0x36100'}  # SCTLR_EL1/2/3
SCTLR_M_C_I = (1 << 0) | (1 << 2) | (1 << 12)  # MMU, data cache, instruction cache
DDR = (0x40000000, 0xC0000000)  # Where U-Boot runs from (relocated to the top)


class Trace32:
    def __init__(self, node, port):
        self.dbg = t32.connect(node=node, port=port, timeout=30)

    def cmd(self, c):
        self.dbg.cmd(c)

    def try_cmd(self, c):
        try:
            self.dbg.cmd(c)
            return None
        except Exception as e:
            return e

    def fnc(self, f):
        return self.dbg.fnc(f)

    def long(self, addr):
        return int(self.fnc(f'Data.Long(ENAHB:{addr:#x})')) & 0xFFFFFFFF


def attach(dbg, jtag_clock, secs):
    """Sets up TRACE32 for core 0 and attaches to it, without resetting it. Retries (e.g. while the board resets)"""
    dbg.try_cmd('SYStem.Mode Down')
    dbg.cmd('SYStem.CPU IMX8MN')
    dbg.cmd('CORE.ASSIGN 1.')  # Cores 1-3 are off (in TF-A) at U-Boot's prompt
    dbg.cmd(f'SYStem.JtagClock {jtag_clock}')
    dbg.cmd('Trace.DISable')
    end = time.time() + secs
    while True:
        err = dbg.try_cmd('SYStem.Mode.Attach')
        if err is None:
            return
        if time.time() > end:
            sys.exit(f'Can\'t attach to the A53 ({err}): is the board on, and TRACE32 on its JTAG (J7)?')
        time.sleep(0.2)


def reset_to_uboot(dbg, jtag_clock, secs):
    # Park the M7 (see above)
    dbg.cmd(f'Data.Set ENAHB:{M7_REGION:#x}++{M7_PARK_SIZE - 1:#x} %Long {M7_PARK_LOOP:#x}')

    dbg.try_cmd(f'Data.Set ENAHB:{WDOG1_WCR:#x} %Word 0')
    start = time.time()
    print('Reset the board (watchdog)')
    time.sleep(0.2)
    attach(dbg, jtag_clock, 10)

    # The mark is left over from what ran before until the reset clears it: wait to see it cleared, then set
    cleared = False
    while time.time() - start < secs:
        try:
            mark = dbg.long(BOOTCMD_MARK)
        except Exception:
            mark = None
        if mark is not None and mark != BOOTCMD_MARK_VALUE:
            cleared = True
        elif mark == BOOTCMD_MARK_VALUE and cleared:
            print(f'U-Boot ran its bootcmd ({time.time() - start:.1f}s)')
            return
        time.sleep(0.05)
    sys.exit(f'U-Boot didn\'t run its bootcmd within {secs}s (this expects p1\'s, which sets {BOOTCMD_MARK:#x} to '
             f'{BOOTCMD_MARK_VALUE}). Reset the board by hand, stop at U-Boot\'s prompt, and run this with --no-reset')


def stop_in_uboot(dbg):
    """Stops core 0, and checks it's in U-Boot (in DDR, at EL1-3): returns its exception level"""
    dbg.cmd('Break')
    pc = int(dbg.fnc('Register(PC)'))
    el = (int(dbg.fnc('Register(CPSR)')) >> 2) & 3
    if el not in SCTLR_EL or not DDR[0] <= pc < DDR[1]:
        sys.exit(f'Core 0 doesn\'t look like it\'s in U-Boot (pc {pc:#x}, EL{el}): not loading')
    print(f'Stopped in U-Boot (pc {pc:#x}, EL{el})')
    return el


def load(dbg, path, addr, size):
    # Clean the caches to DDR: the load bypasses them, and nothing must write back over it later
    dbg.cmd('CACHE.FLUSH DC')
    dbg.cmd('CACHE.FLUSH L2')
    dbg.cmd('SYSTEM.OPTION.DUALPORT ON')
    dbg.cmd('SYSTEM.MEMACCESS.DAP')
    print(f'Loading {path} ({size} bytes) at {addr:#x}')
    start = time.time()
    # dbg.cmd(f'Data.LOAD.Binary "{path}" ENAHB:{addr:#x}')
    dbg.cmd(f'Data.LOAD.Binary "{path}" {addr:#x}')
    secs = time.time() - start
    print(f'Loaded in {secs:.1f}s ({size / secs / 1024:.0f} KiB/s)')


def verify(dbg, addr, data):
    start = time.time()
    dbg.cmd(f'Data.SUM ENAHB:{addr:#x}++{len(data) - 1:#x} /CRC32')
    got = int(dbg.fnc('Data.SUM()')) & 0xFFFFFFFF
    want = zlib.crc32(data)
    if got != want:
        sys.exit(f'The image in DDR is corrupt: CRC32 {got:08x}, should be {want:08x}. Not running it '
                 '(try a slower --jtag-clock)')
    print(f'CRC OK ({want:08x}, {time.time() - start:.1f}s)')


def run(dbg, el, addr):
    sctlr = SCTLR_EL[el]
    value = int(dbg.fnc(f'Data.Quad({sctlr})'))
    dbg.cmd(f'Data.Set {sctlr} %Quad {value & ~SCTLR_M_C_I:#x}')
    dbg.cmd('CACHE.INVALIDATE IC')
    # As U-Boot's go: x0 = argc, x1 = argv
    dbg.cmd('Register.Set X0 0')
    dbg.cmd('Register.Set X1 0')
    dbg.cmd(f'Register.Set PC {addr:#x}')
    dbg.cmd('Go')
    print(f'Running from {addr:#x}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('file', nargs='?', default='build-prox/main.bin', help='the image')
    ap.add_argument('--addr', default=f'{LOAD_ADDR:#x}', help='load and start address')
    ap.add_argument('--no-reset', action='store_true', help='don\'t reset: U-Boot is at its prompt already')
    ap.add_argument('--no-verify', action='store_true', help='don\'t check the image\'s CRC in DDR')
    ap.add_argument('--jtag-clock', default='50MHz', help='TRACE32\'s JTAG clock (default 50MHz)')
    ap.add_argument('--boot-timeout', type=float, default=30, help='seconds to wait for U-Boot after the reset')
    ap.add_argument('--node', default='localhost', help='where PowerView runs (default localhost)')
    ap.add_argument('--port', type=int, default=20000, help='PowerView\'s RCL port (default 20000)')
    args = ap.parse_args()

    path = (Path.cwd() / args.file).resolve()
    if not path.is_file():
        sys.exit(f'Image not found: {path}')
    data = path.read_bytes()
    addr = int(args.addr, 0)

    try:
        dbg = Trace32(args.node, args.port)
    except Exception as e:
        sys.exit(f'Can\'t reach TRACE32 PowerView at {args.node}:{args.port} ({e}): is it running, with RCL on?')

    attach(dbg, args.jtag_clock, 5)
    if not args.no_reset:
        reset_to_uboot(dbg, args.jtag_clock, args.boot_timeout)
    el = stop_in_uboot(dbg)
    load(dbg, path, addr, len(data))
    if not args.no_verify:
        verify(dbg, addr, data)
    run(dbg, el, addr)
    return 0


if __name__ == '__main__':
    sys.exit(main())
