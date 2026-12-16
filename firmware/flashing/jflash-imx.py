#!/usr/bin/env python3
"""Load and run main.bin on the i.MX8M Nano: the EVK, or p1 with the SOM adapter.

It works whatever the board is running now (see docs/firmware-prox.md):

  1. Resets the board: a watchdog (WDOG1) reset, written over the JTAG's AHB access port by the OpenOCD that's running
     (its Tcl port), after parking the M7 (see M7_PARK). Without OpenOCD, press the EVK's reset button when asked.
  2. Stops U-Boot's autoboot, on the A53 console (UART2).
  3. Loads the image at U-Boot's prompt, and runs it (dcache off && icache off && go <addr>). --load picks how:
     tftp (the default): tftp <addr> <file>. The image comes from your TFTP server (U-Boot's serverip): with TFTP_DIR
       set, the build copies main.bin there.
     jtag: OpenOCD writes <file> (a local path) to DDR through the halted A53 (at --jtag-speed: about 1MB/s at 50MHz),
       and U-Boot checks its CRC. For p1, which has no Ethernet.
     ums: U-Boot shares the SOM's eMMC over USB (ums), this copies <file> to its FAT partition (mounted here as
       --ums-volume), then U-Boot loads it from there (fatload). Needs the board's USB (p1: the USB-C jack) on this
       computer.

The console can stay open in a terminal (e.g. minicom): if another program has it open, this only writes to it (it
types keys at U-Boot on a schedule, without reading the replies), and the output shows in that terminal. Then:
  tftp: an error shows in that terminal (U-Boot doesn't run the image).
  jtag: U-Boot's crc32 stores the CRC in DDR, after the image, and this reads it over JTAG: a corrupt image stops
    here, before U-Boot runs it.
  ums: this sees the volume mount and eject here. A fatload error shows in that terminal (U-Boot doesn't run it).
With the console free, this reads it, waits for each step, and reports errors.

Only the Python standard library (macOS/Linux).
"""
import argparse
import glob
import os
import re
import select
import socket
import subprocess
import sys
import termios
import time
import zlib

WDOG1_WCR = 0x30280000  # Writing 0: software reset (SRS) and WDOG_B asserted (WDA)
LOAD_ADDR = 0x40480000  # _A53_IMAGE

# The watchdog reset doesn't stop the M7: it keeps running, or (if held in reset) the reset releases it and it boots
# from its ITCM's vectors again, which still point to the last firmware's M7 image in DDR. Either way, it uses the SD
# card controller while U-Boot boots from that card, and U-Boot stalls. So before the reset, the M7 is held in reset
# and its boot vectors are pointed at a loop in the ITCM (prox's start_m7() loads its own vectors).
SRC_M7RCR = 0x3039000C  # Bit 0 (SW_M7C_NON_SCLR_RST): hold the M7 in reset
M7_PARK = [  # Written at the M7's address 0 (its ITCM)
    0x20020000,  # Initial SP: the top of the DTCM
    0x00000009,  # Reset vector: the code at 0x8 (Thumb)
    0xE7FDBF30,  # 0x8: wfi; 0xA: b 0x8
]
UBOOT_PROMPT = rb'u-boot=> ?$'

# Without reading the console: U-Boot's autoboot countdown starts a few seconds after the reset. Keys typed before
# then wait in the UART's FIFO; U-Boot stops on the first one and the rest land on its command line (cleared with
# Ctrl-C before the command).
BLIND_KEYS_SECS = 3.0


def find_console(port):
    if port:
        return port
    # The EVK's debug USB (an FT4232-type bridge): the A53 console is the interface ending in 1
    ports = sorted(glob.glob('/dev/cu.usbserial-*1')) or sorted(glob.glob('/dev/ttyUSB1'))
    if len(ports) != 1:
        sys.exit(f'Which console? Found {ports or "none"}: give --port (or set IMX_CONSOLE)')
    return ports[0]


def console_users(port):
    """PIDs and names of the other programs that have the console open (both macOS device nodes for it)"""
    nodes = {port, port.replace('/dev/cu.', '/dev/tty.'), port.replace('/dev/tty.', '/dev/cu.')}
    nodes = [n for n in nodes if os.path.exists(n)]
    try:
        out = subprocess.run(['lsof', '-F', 'pc', *nodes], capture_output=True, text=True).stdout
    except FileNotFoundError:
        return []
    users, pid = [], None
    for line in out.splitlines():
        if line.startswith('p'):
            pid = line[1:]
        elif line.startswith('c') and pid:
            users.append(f'{line[1:]} ({pid})')
    return users


class OpenOcd:
    def __init__(self, host, port):
        self.sock = socket.create_connection((host, port), timeout=5)

    def cmd(self, c, timeout=5):
        self.sock.settimeout(timeout)
        self.sock.sendall(c.encode() + b'\x1a')
        buf = b''
        while not buf.endswith(b'\x1a'):
            d = self.sock.recv(4096)
            if not d:
                raise ConnectionError('OpenOCD closed the connection')
            buf += d
        return buf[:-1].decode(errors='replace')


def park_m7(ocd, ahb, m7):
    """Point the M7's boot vectors at a loop (M7_PARK) and hold it in reset; the board's reset releases it there.

    The vectors are written through the M7's own debug port, with it halted: the AHB access port doesn't reliably
    reach the ITCM (with the M7 running, reads return a stale word and writes get lost; in reset, they fail). It can
    only be halted out of reset, so if it's held in reset, it's restarted first (with the self-clearing reset:
    clearing the hold alone leaves it in reset)."""
    def read_words(target, addr, n):
        reply = ocd.cmd(f'{target} read_memory {addr:#x} 32 {n}')
        try:
            return [int(w, 0) for w in reply.split()]
        except ValueError:
            return []

    def write_words(target, addr, words):
        ocd.cmd(f'{target} write_memory {addr:#x} 32 {{{" ".join(f"{w:#x}" for w in words)}}}')

    rcr = read_words(ahb, SRC_M7RCR, 1)
    if not rcr or not m7:
        print('Warning: can\'t reach the M7 to park it (U-Boot may stall while the M7 uses the SD card)')
        return
    held = rcr[0] & 1
    rcr = rcr[0] & ~0b11
    if held:
        write_words(ahb, SRC_M7RCR, [rcr | 0b10])
        time.sleep(0.05)

    # (Right after OpenOCD starts, the first try can fail: the M7's examination is deferred until then)
    replies = []
    for _ in range(3):
        replies = [ocd.cmd(f'{m7} arp_examine'),  # Needed once after OpenOCD starts, harmless after
                   ocd.cmd(f'{m7} arp_halt'),
                   ocd.cmd(f'{m7} arp_waitstate halted 500')]
        write_words(m7, 0, M7_PARK)
        if read_words(m7, 0, len(M7_PARK)) == M7_PARK:
            break
        time.sleep(0.1)
    else:
        print('Warning: couldn\'t park the M7 (U-Boot may stall while the M7 uses the SD card). OpenOCD said: '
              + ' / '.join(r.strip() for r in replies if r.strip()))
    write_words(ahb, SRC_M7RCR, [rcr | 0b01])


def reset_board(host, port):
    try:
        ocd = OpenOcd(host, port)
    except OSError as e:
        print(f'OpenOCD isn\'t at {host}:{port} ({e}): press the EVK\'s reset button now')
        return
    targets = ocd.cmd('target names').split()
    ahb = next((t for t in targets if t.endswith('.ahb')), None)
    if ahb:
        # The write's own reply can be empty even when it fails: check the AP can read first
        probe = ocd.cmd(f'{ahb} read_memory {WDOG1_WCR:#x} 16 1')
        if 'fail' in probe.lower() or 'error' in probe.lower():
            reply = probe
        else:
            park_m7(ocd, ahb, next((t for t in targets if t.endswith(('.m4', '.m7'))), None))
            reply = ocd.cmd(f'{ahb} mwh {WDOG1_WCR:#x} 0')
    else:
        # No AHB access port: through a halted A53 (physical address: whatever MMU setup it has)
        ocd.cmd('halt')
        reply = ocd.cmd(f'mwh phys {WDOG1_WCR:#x} 0')
    if 'fail' in reply.lower() or 'error' in reply.lower():
        # Don't go on: the keys and the command would go to whatever is running instead of U-Boot
        sys.exit(f'OpenOCD couldn\'t reset the board ({reply.strip()}): restart OpenOCD, or reset the board '
                 'by hand and run this with --no-reset')
    print('Reset the board (watchdog, over OpenOCD)')


class Console:
    def __init__(self, port, read):
        self.read = read
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        a = termios.tcgetattr(self.fd)
        a[0] = 0
        a[1] = 0
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        a[3] = 0
        a[4] = a[5] = termios.B115200
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        if read:
            termios.tcflush(self.fd, termios.TCIFLUSH)
        self.buf = b''

    def write(self, b):
        os.write(self.fd, b)

    def wait_for(self, patterns, secs, echo=None):
        """Read until one of the regexes matches the output since the call: returns its index, or None on timeout"""
        start, end = len(self.buf), time.time() + secs
        while time.time() < end:
            r, _, _ = select.select([self.fd], [], [], 0.05)
            if not r:
                continue
            try:
                d = os.read(self.fd, 4096)
            except BlockingIOError:
                continue
            self.buf += d
            if echo:
                echo(d)
            for i, p in enumerate(patterns):
                if re.search(p, self.buf[start:], re.M):
                    return i
        return None


def run_uboot(con, cmd, secs=10):
    """Runs a U-Boot command and returns its output (None if the prompt doesn't come back in time)"""
    start = len(con.buf)
    con.write(cmd.encode() + b'\r')
    if con.wait_for([UBOOT_PROMPT], secs) is None:
        return None
    return con.buf[start:].decode(errors='replace')


def load_jtag(con, host, port, path, addr, speed_khz):
    """Writes the file to DDR through the halted A53 (OpenOCD's load_image), then checks it with U-Boot's crc32"""
    data = open(path, 'rb').read()
    addr = int(addr, 0)
    # The caches off first, so the writes reach DDR and U-Boot's later flush doesn't overwrite them
    if con.read:
        if run_uboot(con, 'dcache off; icache off') is None:
            sys.exit('No U-Boot prompt after dcache off')
    else:
        con.write(b'dcache off; icache off\r')
        time.sleep(0.5)

    ocd = OpenOcd(host, port)
    targets = ocd.cmd('target names').split()
    a53 = next((t for t in targets if t.endswith('.a53.0')), None)
    if not a53:
        sys.exit(f'No A53 target in OpenOCD (targets: {targets})')
    old_speed = re.search(r'(\d+)', ocd.cmd('adapter speed'))
    ocd.cmd(f'adapter speed {speed_khz}')
    ocd.cmd(f'targets {a53}')
    ocd.cmd('halt')
    print(f'Loading {path} ({len(data)} bytes) over JTAG at {speed_khz} kHz')
    reply = ocd.cmd(f'load_image {os.path.abspath(path)} {addr} bin', timeout=600)
    want = zlib.crc32(data)
    # (Without the console: where U-Boot's crc32 stores its result, first set to something else)
    crc_addr = (addr + len(data) + 0xFFF) & ~0xFFF
    if not con.read:
        ocd.cmd(f'{a53} write_memory {crc_addr:#x} 32 {{{~want & 0xFFFFFFFF:#x}}}')
    ocd.cmd('resume')
    if old_speed:
        ocd.cmd(f'adapter speed {old_speed.group(1)}')
    m = re.search(r'downloaded (\d+) bytes in ([\d.]+)s', reply)
    if not m or int(m.group(1)) != len(data):
        sys.exit(f'OpenOCD\'s load_image failed: {reply.strip()}')
    print(f'Loaded in {float(m.group(2)):.1f}s')

    if con.read:
        out = run_uboot(con, f'crc32 {addr:#x} {len(data):#x}', 30)
        m = re.search(r'==> ([0-9a-f]{8})', out or '')
        got = int(m.group(1), 16) if m else None
    else:
        con.write(f'crc32 {addr:#x} {len(data):#x} {crc_addr:#x}\r'.encode())
        got = read_stored_crc(ocd, a53, crc_addr, want, ~want & 0xFFFFFFFF, 60)
    if got != want:
        sys.exit(f'The image in DDR is corrupt: crc32 {f"{got:08x}" if got is not None else "?"}, '
                 f'should be {want:08x}')
    print(f'CRC OK ({want:08x})')


def read_stored_crc(ocd, a53, crc_addr, want, unset, secs):
    """Reads the CRC that U-Boot's crc32 stores in DDR over JTAG, once it's there (it changes from unset): None if it
    isn't in time. (U-Boot stores it big-endian: either byte order is taken.)"""
    end = time.time() + secs
    while time.time() < end:
        time.sleep(0.5)
        ocd.cmd('halt')
        reply = ocd.cmd(f'{a53} read_memory {crc_addr:#x} 8 4')
        ocd.cmd('resume')
        try:
            b = bytes(int(x, 0) for x in reply.split())
        except ValueError:
            continue
        if len(b) != 4:
            continue
        values = (int.from_bytes(b, 'big'), int.from_bytes(b, 'little'))
        if want in values:
            return want
        if unset not in values:
            return values[0]
    return None


def load_ums(con, path, addr, volume):
    """Copies the file to the eMMC's FAT partition over USB (U-Boot's ums), then U-Boot loads it with fatload"""
    name = os.path.basename(path)
    if os.path.ismount(volume):
        sys.exit(f'{volume} is already mounted: eject it first')
    con.write(b'ums 0 mmc 2\r')
    end = time.time() + 30
    while not os.path.ismount(volume):
        if time.time() > end:
            con.write(b'\x03')
            sys.exit(f'{volume} didn\'t mount within 30s: is the board\'s USB on this computer?')
        time.sleep(0.25)
    print(f'Copying {path} to {volume}')
    subprocess.run(['cp', '-X', path, os.path.join(volume, name)], check=True)
    subprocess.run(['diskutil', 'eject', volume], check=True, capture_output=True)
    con.write(b'\x03')
    load_cmd = f'fatload mmc 2:1 {addr} {name}'
    if not con.read:
        time.sleep(0.5)
        return load_cmd
    if con.wait_for([UBOOT_PROMPT], 10) is None:
        sys.exit('No U-Boot prompt after ums')
    out = run_uboot(con, load_cmd, 30)
    if not out or 'bytes read' not in out:
        sys.exit(f'fatload failed: {(out or "").strip()}')
    print(next(line.strip() for line in out.splitlines() if 'bytes read' in line))
    return None


def main():
    ap = argparse.ArgumentParser(description=(__doc__ or '').split('\n')[0])
    ap.add_argument('file', nargs='?', default='main.bin',
                    help='the image: as the TFTP server names it (--load tftp), or a local path (jtag, ums)')
    ap.add_argument('--load', choices=['tftp', 'jtag', 'ums'], default='tftp', help='how to load it (see above)')
    ap.add_argument('--jtag-speed', type=int, default=50000, help='JTAG clock for --load jtag, in kHz')
    ap.add_argument('--ums-volume', default='/Volumes/boot', help='where the eMMC\'s FAT partition mounts (ums)')
    ap.add_argument('--port', default=os.environ.get('IMX_CONSOLE'), help='the A53 console (default: auto)')
    ap.add_argument('--openocd', default='localhost:6666', help='OpenOCD\'s Tcl port (default localhost:6666)')
    ap.add_argument('--addr', default=f'{LOAD_ADDR:#x}', help='load and start address')
    ap.add_argument('--no-reset', action='store_true', help='don\'t reset: U-Boot is at its prompt already')
    ap.add_argument('-m', '--monitor', action='store_true', help='then print the console until Ctrl-C')
    args = ap.parse_args()

    port = find_console(args.port)
    users = console_users(port)
    reading = not users
    con = Console(port, reading)
    host, ocd_port = args.openocd.rsplit(':', 1)
    uboot_cmd = f'tftp {args.addr} {args.file} && dcache off && icache off && go {args.addr}'

    if args.load != 'tftp' and not os.path.isfile(args.file):
        sys.exit(f'No such file: {args.file}')

    if not reading:
        print(f'{port} is open in {", ".join(users)}: watch it there (this only types at U-Boot)')
        if args.monitor:
            print('(So no --monitor: the console is in that program)')
        if not args.no_reset:
            reset_board(host, int(ocd_port))
            end = time.time() + BLIND_KEYS_SECS
            while time.time() < end:
                con.write(b' ')
                time.sleep(0.1)
        con.write(b'\x03')
        time.sleep(0.2)
        go_cmd = f'dcache off && icache off && go {args.addr}'
        if args.load == 'jtag':
            load_jtag(con, host, int(ocd_port), args.file, args.addr, args.jtag_speed)
            uboot_cmd = go_cmd
        elif args.load == 'ums':
            uboot_cmd = f'{load_ums(con, args.file, args.addr, args.ums_volume)} && {go_cmd}'
        con.write(uboot_cmd.encode() + b'\r')
        print(f'Sent: {uboot_cmd}')
        return 0

    if not args.no_reset:
        reset_board(host, int(ocd_port))
        if con.wait_for([rb'Hit any key to stop autoboot'], 60) is None:
            sys.exit('No U-Boot autoboot prompt within 60s')
        con.write(b' ')
    else:
        con.write(b'\x03')
    if con.wait_for([UBOOT_PROMPT], 5) is None:
        sys.exit('No U-Boot prompt')
    print('At U-Boot\'s prompt')

    if args.load == 'jtag':
        load_jtag(con, host, int(ocd_port), args.file, args.addr, args.jtag_speed)
        uboot_cmd = f'dcache off && icache off && go {args.addr}'
    elif args.load == 'ums':
        load_ums(con, args.file, args.addr, args.ums_volume)
        uboot_cmd = f'dcache off && icache off && go {args.addr}'
    con.write(uboot_cmd.encode() + b'\r')

    partial = ''

    def progress(d):
        nonlocal partial
        *lines, partial = (partial + d.decode(errors='replace').replace('\r', '')).split('\n')
        for line in lines:
            if re.search(r'Bytes transferred|TFTP error|not found|Retry count|ERROR|Starting application', line):
                print(line.strip())

    i = con.wait_for([rb'## Starting application', UBOOT_PROMPT], 120, progress)
    if i != 0:
        sys.exit('The load failed (see above)' if i == 1 else 'Timed out loading')
    print(f'Running {args.file}')

    if args.monitor:
        try:
            con.wait_for([], 1e9, lambda d: sys.stdout.write(d.decode(errors='replace').replace('\r', '')))
        except KeyboardInterrupt:
            pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
