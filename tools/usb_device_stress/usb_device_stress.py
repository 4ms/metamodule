#!/usr/bin/env python3
"""Stress the MetaModule's USB device side from the computer it is plugged into.

Loops, until Ctrl-C:
  - writes a file of pseudo-random data to the Developer Mode drive (DEV_MM),
    flushes it to the module, reads it back past the host's cache, and checks
    every byte;
  - optionally (--console), sends `status` to the USB console over and over,
    checks each one is answered, and logs everything the console prints;
  - optionally (--midi), sends numbered MIDI messages at a steady rate and
    checks every one comes back, in order, and how late. Needs the USB MIDI
    Echo module playing on the module (usb-midi-echo.yml; see README.md).

Meant for testing the OTG DMA change while the module is busy with other
things (inserting an SD card full of patches, sending a patch over WiFi, ...).
Each line is timestamped so it can be matched up with what was done when.
Run the same thing on a build without the change for a baseline.

The drive must stay mounted: this never ejects it (an eject makes the module
install from the drive). Test files are named dmatest_*.bin, so the module
ignores them, and are deleted at the end. --no-drive leaves the drive alone.

macOS and Linux. Standard library only.

  tools/usb_device_stress/usb_device_stress.py
  tools/usb_device_stress/usb_device_stress.py --console auto --midi --log console.log
  tools/usb_device_stress/usb_device_stress.py --no-drive --midi --midi-rate 3000
"""

import argparse
import errno
import fcntl
import glob
import mmap
import os
import random
import re
import select
import shutil
import signal
import sys
import threading
import time
import tty

IS_MAC = sys.platform == "darwin"
IS_LINUX = sys.platform.startswith("linux")

F_NOCACHE = 48  # macOS: don't keep this file's data in the buffer cache
F_FULLFSYNC = 51  # macOS: flush all the way to the device

CHUNK = 1 << 20  # bytes per read/write call
MB = 1 << 20

# USB 2.0 high-speed bulk tops out around 40-45 MB/s in practice. A read much
# faster than this did not come from the module.
CACHED_READ_MBPS = 60.0

use_direct = True  # Linux: O_DIRECT, dropped if the filesystem refuses it

ERROR_PATTERN = re.compile(r"error|err:|abort|overrun|timed out|fail|fault|unaligned", re.IGNORECASE)


def ts():
    return time.strftime("%H:%M:%S")


def find_drive(arg):
    if arg:
        return arg
    candidates = ["/Volumes/DEV_MM"]
    user = os.environ.get("USER", "")
    candidates += [f"/media/{user}/DEV_MM", f"/run/media/{user}/DEV_MM", "/mnt/DEV_MM"]
    for c in candidates:
        if os.path.isdir(c):
            return c
    sys.exit("Can't find the DEV_MM drive. Turn on Developer Mode on the module "
             "(Settings > Prefs > USB), or pass --drive <mount point>.")


def find_console(arg):
    if arg != "auto":
        return arg
    ports = sorted(glob.glob("/dev/cu.usbmodem*") if IS_MAC else glob.glob("/dev/ttyACM*"))
    if len(ports) == 1:
        return ports[0]
    if not ports:
        sys.exit("No USB console port found; pass --console <port>")
    sys.exit(f"Several USB console ports ({', '.join(ports)}); pass --console <port>")


def open_uncached(path, flags):
    """Open so reads come from the module, not the host's cache."""
    if IS_LINUX and use_direct:
        flags |= getattr(os, "O_DIRECT", 0)
    fd = os.open(path, flags, 0o644)
    if IS_MAC:
        fcntl.fcntl(fd, getattr(fcntl, "F_NOCACHE", F_NOCACHE), 1)
    return fd


def flush_to_device(fd):
    if IS_MAC:
        try:
            fcntl.fcntl(fd, getattr(fcntl, "F_FULLFSYNC", F_FULLFSYNC))
            return
        except OSError:
            pass
    os.fsync(fd)


def drop_cache(fd):
    fadvise = getattr(os, "posix_fadvise", None)
    if fadvise:
        try:
            fadvise(fd, 0, 0, getattr(os, "POSIX_FADV_DONTNEED"))
        except OSError:
            pass


class Stats:
    def __init__(self):
        self.iterations = 0
        self.ok = 0
        self.mismatches = 0
        self.io_errors = 0
        self.bytes_written = 0
        self.bytes_read = 0
        self.write_mbps = []
        self.read_mbps = []


class Console:
    """Sends `status` to the module's USB console and logs everything it prints."""

    def __init__(self, port, log_path, interval):
        self.port = port
        self.interval = interval
        self.log = open(log_path, "a", buffering=1) if log_path else None
        self.sent = 0
        self.answered = 0
        self.busy = 0
        self.timeouts = 0
        self.error_lines = []
        self._waiting_since = None
        self._line = ""
        self._stop = threading.Event()
        self._lock = threading.Lock()
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.fd)
        self.thread = threading.Thread(target=self._run, daemon=True)

    def start(self):
        if self.log:
            self.log.write(f"\n==== {time.strftime('%Y-%m-%d %H:%M:%S')} start ====\n")
        self.thread.start()

    def stop(self):
        self._stop.set()
        self.thread.join(timeout=2)
        os.close(self.fd)
        if self.log:
            self.log.close()

    def summary(self):
        with self._lock:
            return f"console {self.answered}/{self.sent}" + (f" busy {self.busy}" if self.busy else "") + \
                (f" TIMEOUT {self.timeouts}" if self.timeouts else "") + \
                (f" err-lines {len(self.error_lines)}" if self.error_lines else "")

    def _send_status(self):
        try:
            os.write(self.fd, b"status\r")
        except OSError as e:
            self._note(f"[host] write to console failed: {e}")
            return
        with self._lock:
            self.sent += 1
        self._waiting_since = time.monotonic()

    def _note(self, line):
        if self.log:
            self.log.write(f"{ts()} {line}\n")

    def _got_line(self, line):
        self._note(line)
        with self._lock:
            if "Developer drive:" in line and self._waiting_since is not None:
                self.answered += 1
                self._waiting_since = None
            elif "Busy, try again" in line and self._waiting_since is not None:
                self.busy += 1
                self._waiting_since = None
            elif ERROR_PATTERN.search(line):
                self.error_lines.append(f"{ts()} {line}")
                print(f"[{ts()}] console: {line}", flush=True)

    def _run(self):
        last_sent = 0.0
        while not self._stop.is_set():
            now = time.monotonic()
            if self._waiting_since is not None and now - self._waiting_since > 3.0:
                with self._lock:
                    self.timeouts += 1
                self._note("[host] no answer to status in 3 s")
                print(f"[{ts()}] console: no answer to `status` in 3 s", flush=True)
                self._waiting_since = None
            if self._waiting_since is None and now - last_sent >= self.interval:
                self._send_status()
                last_sent = now

            r, _, _ = select.select([self.fd], [], [], 0.05)
            if not r:
                continue
            try:
                data = os.read(self.fd, 4096)
            except BlockingIOError:
                continue
            except OSError as e:
                self._note(f"[host] console read failed: {e}")
                print(f"[{ts()}] console read failed: {e}; is the module still connected?", flush=True)
                time.sleep(1)
                continue
            text = re.sub(r"\x1b\[[0-9;]*[A-Za-z]", "", data.decode("utf-8", "replace"))
            for ch in text:
                if ch in "\r\n":
                    if self._line.strip():
                        self._got_line(self._line.rstrip())
                    self._line = ""
                else:
                    self._line += ch


def compare(expected, got):
    """First differing offset and how many bytes and 512-byte sectors differ."""
    first = None
    diff_bytes = 0
    sectors = set()
    for off in range(0, len(expected), 512):
        a = expected[off:off + 512]
        b = got[off:off + 512]
        if a != b:
            sectors.add(off // 512)
            for i, (x, y) in enumerate(zip(a, b)):
                if x != y:
                    diff_bytes += 1
                    if first is None:
                        first = off + i
            diff_bytes += abs(len(a) - len(b))
    return first, diff_bytes, sorted(sectors)


def run_once(drive, size, seed, it, buf, stats):
    name = f"dmatest_{it % 2}.bin"
    path = os.path.join(drive, name)
    data = random.Random(seed * 1_000_003 + it).randbytes(size)

    if os.path.exists(path):
        os.remove(path)

    # Write
    t0 = time.monotonic()
    fd = open_uncached(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC)
    try:
        for off in range(0, size, CHUNK):
            n = min(CHUNK, size - off)
            buf[:n] = data[off:off + n]
            done = 0
            while done < n:
                done += os.write(fd, memoryview(buf)[done:n])
        flush_to_device(fd)
        drop_cache(fd)
    finally:
        os.close(fd)
    t_write = time.monotonic() - t0
    stats.bytes_written += size

    # Read back
    got = bytearray()
    t0 = time.monotonic()
    fd = open_uncached(path, os.O_RDONLY)
    try:
        while len(got) < size:
            n = os.readv(fd, [buf])
            if n == 0:
                break
            got += buf[:n]
        drop_cache(fd)
    finally:
        os.close(fd)
    t_read = time.monotonic() - t0
    stats.bytes_read += len(got)

    wr = size / MB / t_write if t_write > 0 else 0.0
    rd = len(got) / MB / t_read if t_read > 0 else 0.0
    stats.write_mbps.append(wr)
    stats.read_mbps.append(rd)

    if bytes(got) == data:
        stats.ok += 1
        verdict = "OK"
    else:
        stats.mismatches += 1
        first, diff_bytes, sectors = compare(data, bytes(got))
        bad = f"usb_device_stress_bad_{it}.bin"
        with open(bad, "wb") as f:
            f.write(got)
        shown = ", ".join(str(s) for s in sectors[:8]) + (" ..." if len(sectors) > 8 else "")
        verdict = (f"MISMATCH: {diff_bytes} bytes in {len(sectors)} sectors (first at byte {first}, "
                   f"sectors {shown}), read {len(got)} of {size}; readback saved to {bad}")
        if first is not None:
            lo = first & ~15
            verdict += f"\n    expected @{lo}: {data[lo:lo + 16].hex(' ')}" \
                       f"\n    got      @{lo}: {bytes(got[lo:lo + 16]).hex(' ')}"

    cached = " (read cached?)" if rd > CACHED_READ_MBPS else ""
    return f"write {wr:5.1f} MB/s  read {rd:5.1f} MB/s{cached}  {verdict}"


class MacMidiPort:
    """CoreMIDI through ctypes: the source and destination whose name contains `match`."""

    def __init__(self, match, on_bytes):
        import ctypes
        import platform
        from ctypes import CFUNCTYPE, POINTER, byref, c_bool, c_char_p, c_int32, c_long, c_uint16, c_uint32, \
            c_uint64, c_ulong, c_void_p
        self.ct = ctypes
        self.c_uint32, self.c_uint16 = c_uint32, c_uint16
        self.align4 = platform.machine() == "arm64"  # MIDIPacketNext aligns packets to 4 bytes on ARM
        self.on_bytes = on_bytes

        cm = ctypes.CDLL("/System/Library/Frameworks/CoreMIDI.framework/CoreMIDI")
        cf = ctypes.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")
        self.cm = cm
        utf8 = 0x08000100
        cf.CFStringCreateWithCString.restype = c_void_p
        cf.CFStringCreateWithCString.argtypes = [c_void_p, c_char_p, c_uint32]
        cf.CFStringGetCString.restype = c_bool
        cf.CFStringGetCString.argtypes = [c_void_p, c_char_p, c_long, c_uint32]
        cf.CFRelease.argtypes = [c_void_p]
        for f in ("MIDIGetNumberOfSources", "MIDIGetNumberOfDestinations"):
            getattr(cm, f).restype = c_ulong
        for f in ("MIDIGetSource", "MIDIGetDestination"):
            getattr(cm, f).restype = c_uint32
            getattr(cm, f).argtypes = [c_ulong]
        cm.MIDIObjectGetStringProperty.restype = c_int32
        cm.MIDIObjectGetStringProperty.argtypes = [c_uint32, c_void_p, POINTER(c_void_p)]
        self.ReadProc = CFUNCTYPE(None, c_void_p, c_void_p, c_void_p)
        cm.MIDIClientCreate.restype = c_int32
        cm.MIDIClientCreate.argtypes = [c_void_p, c_void_p, c_void_p, POINTER(c_uint32)]
        cm.MIDIInputPortCreate.restype = c_int32
        cm.MIDIInputPortCreate.argtypes = [c_uint32, c_void_p, self.ReadProc, c_void_p, POINTER(c_uint32)]
        cm.MIDIOutputPortCreate.restype = c_int32
        cm.MIDIOutputPortCreate.argtypes = [c_uint32, c_void_p, POINTER(c_uint32)]
        cm.MIDIPortConnectSource.restype = c_int32
        cm.MIDIPortConnectSource.argtypes = [c_uint32, c_uint32, c_void_p]
        cm.MIDIPacketListInit.restype = c_void_p
        cm.MIDIPacketListInit.argtypes = [c_void_p]
        cm.MIDIPacketListAdd.restype = c_void_p
        cm.MIDIPacketListAdd.argtypes = [c_void_p, c_ulong, c_void_p, c_uint64, c_ulong, c_char_p]
        cm.MIDISend.restype = c_int32
        cm.MIDISend.argtypes = [c_uint32, c_uint32, c_void_p]
        cm.MIDIClientDispose.argtypes = [c_uint32]
        def name_of(obj):
            # Device endpoints have a display name ("MetaModule MIDI"); virtual ones only a name.
            # (These constants are null until the process has a CoreMIDI client.)
            for prop in (c_void_p.in_dll(cm, k).value for k in ("kMIDIPropertyDisplayName", "kMIDIPropertyName")):
                out = c_void_p()
                if cm.MIDIObjectGetStringProperty(obj, prop, byref(out)) != 0 or not out.value:
                    continue
                buf = ctypes.create_string_buffer(256)
                cf.CFStringGetCString(out.value, buf, 256, utf8)
                cf.CFRelease(out.value)
                return buf.value.decode("utf-8", "replace")
            return "(unnamed)"

        def pick(count, get, kind):
            # The endpoint list fills in asynchronously after the client is created
            deadline = time.monotonic() + 2.0
            while True:
                names = [(get(i), name_of(get(i))) for i in range(count())]
                hits = [(ref, n) for ref, n in names if match.lower() in n.lower()]
                if hits or time.monotonic() > deadline:
                    break
                time.sleep(0.1)
            if len(hits) != 1:
                listed = ", ".join(n for _, n in names) or "none"
                sys.exit(f"MIDI {kind}: {len(hits)} match '{match}' (found: {listed}); pass --midi <name>")
            return hits[0]

        def cfstr(t):
            return cf.CFStringCreateWithCString(None, t.encode(), utf8)

        # The endpoint lists are empty until this process has a client
        self.client, self.inport, self.outport = c_uint32(), c_uint32(), c_uint32()
        if cm.MIDIClientCreate(cfstr("usb_device_stress"), None, None, byref(self.client)) != 0:
            sys.exit("CoreMIDI: creating the client failed")

        self.src, src_name = pick(cm.MIDIGetNumberOfSources, cm.MIDIGetSource, "sources")
        self.dst, dst_name = pick(cm.MIDIGetNumberOfDestinations, cm.MIDIGetDestination, "destinations")
        self.name = src_name if src_name == dst_name else f"{src_name} / {dst_name}"

        self._read_cb = self.ReadProc(self._read)  # keep a reference, or it is freed under CoreMIDI
        for status, what in ((cm.MIDIInputPortCreate(self.client, cfstr("in"), self._read_cb, None, byref(self.inport)), "input port"),
                             (cm.MIDIOutputPortCreate(self.client, cfstr("out"), byref(self.outport)), "output port"),
                             (cm.MIDIPortConnectSource(self.inport, self.src, None), "connect")):
            if status != 0:
                sys.exit(f"CoreMIDI: creating the {what} failed ({status})")
        self.pkt_buf = ctypes.create_string_buffer(65536)

    def _read(self, pktlist, _refcon, _conn):
        now = time.monotonic()
        n = self.c_uint32.from_address(pktlist).value
        p = pktlist + 4
        for _ in range(n):
            length = self.c_uint16.from_address(p + 8).value
            self.on_bytes(self.ct.string_at(p + 10, length), now)
            p += 10 + length
            if self.align4:
                p = (p + 3) & ~3

    def send(self, msgs):
        """msgs: a list of 3-byte messages"""
        for i in range(0, len(msgs), 4000):
            lst = self.ct.addressof(self.pkt_buf)
            pkt = self.cm.MIDIPacketListInit(lst)
            for m in msgs[i:i + 4000]:
                pkt = self.cm.MIDIPacketListAdd(lst, len(self.pkt_buf), pkt, 0, len(m), m)
                if not pkt:
                    raise RuntimeError("MIDI packet list overflow")
            self.cm.MIDISend(self.outport, self.dst, lst)

    def close(self):
        self.cm.MIDIClientDispose(self.client)


class LinuxMidiPort:
    """ALSA raw MIDI: /dev/snd/midiC<card>D0 of the card whose name contains `match`."""

    def __init__(self, match, on_bytes):
        self.on_bytes = on_bytes
        cards = open("/proc/asound/cards").read().splitlines()
        hits = [ln for ln in cards if re.match(r"\s*\d+ \[", ln) and match.lower() in ln.lower()]
        if len(hits) != 1:
            sys.exit(f"MIDI: {len(hits)} sound cards match '{match}'; pass --midi <name> or --midi /dev/snd/midiCxDy")
        card = int(hits[0].split()[0])
        devs = sorted(glob.glob(f"/dev/snd/midiC{card}D*"))
        if not devs:
            sys.exit(f"MIDI: card {card} has no raw MIDI device")
        self._open(devs[0], hits[0].split("- ", 1)[-1].strip())

    def _open(self, dev, name):
        self.name = f"{name} ({dev})"
        self.fd = os.open(dev, os.O_RDWR | os.O_NONBLOCK)
        self._stop = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        while not self._stop.is_set():
            r, _, _ = select.select([self.fd], [], [], 0.05)
            if r:
                try:
                    data = os.read(self.fd, 4096)
                except BlockingIOError:
                    continue
                self.on_bytes(data, time.monotonic())

    def send(self, msgs):
        data = b"".join(msgs)
        while data:
            try:
                n = os.write(self.fd, data)
                data = data[n:]
            except BlockingIOError:
                time.sleep(0.0005)

    def close(self):
        self._stop.set()
        self.thread.join(timeout=1)
        os.close(self.fd)


class MidiLoop:
    """Sends numbered Control Change messages and checks they all come back, in order.

    Needs the USB MIDI Echo module playing on the module (usb-midi-echo.yml).
    The number is spread over the channel, the controller (0-119: 120-127 are
    channel mode messages) and the value, so every message differs from the
    last few hundred thousand.
    """

    SEQ_MOD = 16 * 120 * 128
    LOST_AFTER = 2.0  # seconds without an echo
    REMEMBER = 60.0  # seconds to remember what happened to each number

    # What an echo that isn't the first echo of a pending message is:
    #   late:      its message was already counted lost (it took > LOST_AFTER); un-counts the loss
    #   duplicate: its message had already come back
    #   unknown:   never sent (in the last REMEMBER s): a corrupted message

    def __init__(self, match, rate):
        self.rate = rate
        self.lock = threading.Lock()
        self.pending = {}  # seq -> time sent
        self.order = []  # (time sent, seq), oldest first
        self.order_head = 0
        self.next_seq = 0
        self.last_rx = None
        self.tot = dict(sent=0, received=0, lost=0, late=0, duplicate=0, unknown=0, reordered=0, other=0)
        self.recent = {}  # seq -> ("rx" | "lost", time), for REMEMBER s
        self.recent_order = []  # (time, seq), oldest first
        self.events = []  # first few duplicate/unknown echoes, for the summary
        self.lat_all = []
        self._interval_reset()
        self.parse_status = 0
        self.parse_data = []
        self.hinted = False
        port_cls = MacMidiPort if IS_MAC else LinuxMidiPort
        if IS_LINUX and match.startswith("/dev/"):
            self.port = LinuxMidiPort.__new__(LinuxMidiPort)
            self.port.on_bytes = self._on_bytes
            self.port._open(match, match)
        else:
            self.port = port_cls(match, self._on_bytes)
        self._stop = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True)

    def _interval_reset(self):
        self.iv = dict(sent=0, received=0, lost=0, late=0, duplicate=0, unknown=0, reordered=0)
        self.iv_dup_back = []  # for duplicates: how many messages ago the first echo was
        self.iv_lat = []

    @classmethod
    def encode(cls, seq):
        ch, rest = divmod(seq, 120 * 128)
        cc, val = divmod(rest, 128)
        return bytes([0xB0 | ch, cc, val])

    def start(self):
        self.t0 = time.monotonic()
        self.thread.start()

    def stop(self):
        self._stop.set()
        self.thread.join(timeout=2)
        time.sleep(0.5)  # let the last echoes arrive
        with self.lock:
            self._expire(time.monotonic() + self.LOST_AFTER)
        self.port.close()

    def _count(self, key, n=1):
        self.tot[key] += n
        if key in self.iv:
            self.iv[key] += n

    def _run(self):
        while not self._stop.is_set():
            now = time.monotonic()
            due = int((now - self.t0) * self.rate) - self.tot["sent"]
            if due > 0:
                due = min(due, max(1, self.rate // 10))  # don't catch up a long stall in one burst
                msgs = []
                with self.lock:
                    for _ in range(due):
                        seq = self.next_seq
                        self.next_seq = (seq + 1) % self.SEQ_MOD
                        self.pending[seq] = now
                        self.order.append((now, seq))
                        msgs.append(self.encode(seq))
                    self._count("sent", due)
                    self._expire(now)
                self.port.send(msgs)
                if not self.hinted and now - self.t0 > 3 and self.tot["received"] == 0:
                    self.hinted = True
                    print(f"[{ts()}] midi: nothing has come back after 3 s. Is the USB MIDI Echo patch "
                          f"(usb-midi-echo.yml) playing on the module?", flush=True)
            time.sleep(0.001)

    def _expire(self, now):
        # Caller holds the lock
        while self.order_head < len(self.order) and self.order[self.order_head][0] < now - self.LOST_AFTER:
            _, seq = self.order[self.order_head]
            self.order_head += 1
            if self.pending.pop(seq, None) is not None:
                self._count("lost")
                self._remember(seq, "lost", now)
        while self.recent_order and self.recent_order[0][0] < now - self.REMEMBER:
            t, seq = self.recent_order.pop(0)
            if seq in self.recent and self.recent[seq][1] == t:
                del self.recent[seq]
        if self.order_head > 100000:
            del self.order[:self.order_head]
            self.order_head = 0

    def _remember(self, seq, what, now):
        self.recent[seq] = (what, now)
        self.recent_order.append((now, seq))

    def _on_bytes(self, data, now):
        msgs = []
        for b in data:
            if b >= 0xF8:  # real-time: can sit anywhere, even inside another message
                self.tot["other"] += 1
                continue
            if b & 0x80:
                self.parse_status = b
                self.parse_data = []
                if b >= 0xF0:
                    self.tot["other"] += 1
                continue
            if self.parse_status < 0x80 or self.parse_status >= 0xF0:
                continue  # sysex data, or nothing to attach it to
            self.parse_data.append(b)
            need = 1 if (self.parse_status & 0xF0) in (0xC0, 0xD0) else 2
            if len(self.parse_data) == need:
                msgs.append(bytes([self.parse_status] + self.parse_data))
                self.parse_data = []  # running status: keep the status byte
        if not msgs:
            return
        with self.lock:
            for m in msgs:
                if (m[0] & 0xF0) != 0xB0 or len(m) != 3 or m[1] >= 120:
                    self.tot["other"] += 1
                    continue
                seq = (m[0] & 0x0F) * 120 * 128 + m[1] * 128 + m[2]
                t = self.pending.pop(seq, None)
                if t is None:
                    seen = self.recent.get(seq)
                    if seen and seen[0] == "lost":
                        self._count("late")
                        self.tot["lost"] -= 1  # it wasn't lost after all
                        self.recent[seq] = ("rx", seen[1])
                    elif seen:
                        self._count("duplicate")
                        back = (self.last_rx - seq) % self.SEQ_MOD if self.last_rx is not None else 0
                        self.iv_dup_back.append(back)
                        if len(self.events) < 10:
                            self.events.append(f"{ts()} duplicate of #{seq}, {back} messages back, "
                                               f"first echoed {(now - seen[1]) * 1000:.0f} ms earlier")
                    else:
                        self._count("unknown")
                        if len(self.events) < 10:
                            self.events.append(f"{ts()} unknown message {m.hex(' ')} (#{seq}, never sent)")
                    continue
                self._count("received")
                self._remember(seq, "rx", now)
                lat = (now - t) * 1000
                self.iv_lat.append(lat)
                self.lat_all.append(lat)
                if self.last_rx is not None and (seq - self.last_rx) % self.SEQ_MOD > self.SEQ_MOD // 2:
                    self._count("reordered")
                self.last_rx = seq

    @staticmethod
    def _lat(xs):
        if not xs:
            return "lat -"
        xs = sorted(xs)
        return f"lat {sum(xs) / len(xs):.1f}/{xs[int(len(xs) * 0.99)]:.1f}/{xs[-1]:.1f} ms"

    def failed(self):
        t = self.tot
        return t["lost"] or t["duplicate"] or t["unknown"] or t["reordered"]

    def summary(self):
        """Since the last call"""
        with self.lock:
            iv, lat, back = self.iv, self.iv_lat, self.iv_dup_back
            self._interval_reset()
        s = f"midi {iv['received']}/{iv['sent']} {self._lat(lat)}"
        for k in ("lost", "late", "duplicate", "unknown", "reordered"):
            if iv[k]:
                s += f" {k.upper()} {iv[k]}"
                if k == "duplicate":
                    s += f" ({min(back)}-{max(back)} back)"
        return s

    def total(self):
        t = self.tot
        s = (f"midi: sent {t['sent']}, echoed {t['received']}, lost {t['lost']} (+{t['late']} late, > "
             f"{self.LOST_AFTER:.0f} s), duplicates {t['duplicate']}, unknown {t['unknown']}, "
             f"out of order {t['reordered']}; {self._lat(self.lat_all)} (mean/99%/max)")
        if t["other"]:
            s += f"; {t['other']} other messages ignored"
        for e in self.events:
            s += f"\n    {e}"
        return s


def wait_for_drive(drive, stop):
    print(f"[{ts()}] waiting for {drive} to come back ...", flush=True)
    while not stop.is_set():
        if os.path.isdir(drive):
            try:
                os.listdir(drive)
                print(f"[{ts()}] {drive} is back", flush=True)
                return
            except OSError:
                pass
        time.sleep(0.5)


def fmt_rates(xs):
    if not xs:
        return "-"
    return f"min {min(xs):.1f} / mean {sum(xs) / len(xs):.1f} / max {max(xs):.1f} MB/s"


def main():
    global use_direct
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--drive", help="mount point of the DEV_MM drive (default: find it)")
    p.add_argument("--no-drive", action="store_true", help="leave the drive alone (test the console and/or MIDI only)")
    p.add_argument("--size", type=float, default=4, help="test file size in MB (default 4, at most 7)")
    p.add_argument("--iterations", type=int, default=0, help="stop after this many passes (default: until Ctrl-C)")
    p.add_argument("--seed", type=int, default=1, help="seed for the test data")
    p.add_argument("--pause", type=float, default=0.0, help="seconds between passes")
    p.add_argument("--console", help="also exercise the USB console: its port, or 'auto'")
    p.add_argument("--status-interval", type=float, default=0.5, help="seconds between console `status` commands")
    p.add_argument("--log", help="append everything the console prints to this file")
    p.add_argument("--midi", nargs="?", const="MetaModule",
                   help="also run the MIDI loopback (needs usb-midi-echo.yml playing); optional port name to match")
    p.add_argument("--midi-rate", type=int, default=1000, help="MIDI messages per second (default 1000)")
    p.add_argument("--report", type=float, default=2.0, help="seconds between lines with --no-drive")
    p.add_argument("--keep", action="store_true", help="leave the test files on the drive")
    args = p.parse_args()

    if not (IS_MAC or IS_LINUX):
        sys.exit("macOS and Linux only")
    if args.no_drive and not (args.console or args.midi):
        sys.exit("--no-drive needs --console and/or --midi")

    size = int(args.size * MB) // 512 * 512
    drive = None
    if not args.no_drive:
        if not 0 < size <= 7 * MB:
            sys.exit("--size must be more than 0 and at most 7 (MB): the drive is 16 MB and holds two test files")
        drive = find_drive(args.drive)
        free = shutil.disk_usage(drive).free
        if free < 2 * size:
            sys.exit(f"{drive} has {free / MB:.1f} MB free; {2 * size / MB:.1f} MB needed. "
                     "Remove files or use a smaller --size")

    midi = MidiLoop(args.midi, args.midi_rate) if args.midi else None

    console = None
    if args.console:
        port = find_console(args.console)
        console = Console(port, args.log, args.status_interval)
        console.start()
    if midi:
        midi.start()

    stop = threading.Event()
    signal.signal(signal.SIGINT, lambda *_: stop.set())

    what = [f"drive {drive}, {size / MB:.2f} MB per pass"] if drive else []
    if console:
        what.append(f"console {console.port}")
    if midi:
        what.append(f"MIDI {midi.port.name} at {args.midi_rate}/s")
    print(f"[{ts()}] {', '.join(what)}. Ctrl-C to stop.", flush=True)

    def extras():
        parts = [x.summary() for x in (console, midi) if x]
        return ("  | " + "  | ".join(parts)) if parts else ""

    buf = mmap.mmap(-1, CHUNK)  # page-aligned, as O_DIRECT / F_NOCACHE want
    stats = Stats()
    t_start = time.monotonic()
    it = 0
    while not stop.is_set() and (args.iterations == 0 or it < args.iterations):
        if not drive:
            stop.wait(args.report)
            print(f"[{ts()}]{extras()}", flush=True)
            it += 1
            continue
        try:
            result = run_once(drive, size, args.seed, it, buf, stats)
        except OSError as e:
            if IS_LINUX and use_direct and e.errno == errno.EINVAL:
                use_direct = False
                print(f"[{ts()}] O_DIRECT refused; using fadvise(DONTNEED) to keep reads off the cache", flush=True)
                continue
            stats.io_errors += 1
            stats.iterations += 1
            print(f"[{ts()}] #{it:<4} I/O ERROR: {e}{extras()}", flush=True)
            it += 1
            if not os.path.isdir(drive):
                wait_for_drive(drive, stop)
            else:
                time.sleep(1)
            continue
        stats.iterations += 1
        print(f"[{ts()}] #{it:<4} {result}{extras()}", flush=True)
        it += 1
        if args.pause:
            stop.wait(args.pause)

    elapsed = time.monotonic() - t_start

    if drive and not args.keep:
        for i in range(2):
            try:
                os.remove(os.path.join(drive, f"dmatest_{i}.bin"))
            except OSError:
                pass

    if midi:
        midi.stop()
    if console:
        # Let the last answer arrive
        time.sleep(min(1.0, args.status_interval * 2))
        console.stop()

    print()
    print(f"Ran for {elapsed:.0f} s")
    if drive:
        print(f"  drive: {stats.iterations} passes, {stats.ok} OK, {stats.mismatches} mismatched, "
              f"{stats.io_errors} I/O errors; written {stats.bytes_written / MB:.0f} MB, read {stats.bytes_read / MB:.0f} MB")
        print(f"    write {fmt_rates(stats.write_mbps)}")
        print(f"    read  {fmt_rates(stats.read_mbps)}")
    if midi:
        print(f"  {midi.total()}")
    if console:
        print(f"  {console.summary()}")
        for line in console.error_lines[:20]:
            print(f"    {line}")
        if len(console.error_lines) > 20:
            print(f"    ... {len(console.error_lines) - 20} more" + (f" in {args.log}" if args.log else ""))

    failed = stats.mismatches or stats.io_errors or (console and (console.timeouts or console.error_lines)) \
        or (midi and midi.failed())
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
