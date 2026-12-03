"""Simulated JT-PSM01 speaking the real protocol.

Used by the unit tests and by the GUI's "Demo" port, and can expose itself
on a pseudo terminal so other tools can talk to it::

    python -m psm01.simulator --pty

Behaviour follows the firmware (session gating, protections, reports).
The load is a resistor (default 10 ohm), so CV/CC transitions are visible.
"""
from __future__ import annotations

import os
import struct
import threading
import time
from collections import deque

from . import protocol as P
from .protocol import Item


class SimulatedPSM01:
    def __init__(self, load_ohm: float = 10.0, vin: float = 20.0, rebuilt: bool = True):
        self.load = load_ohm
        self.vin = vin
        self.rebuilt = rebuilt
        self.vset, self.iset = 5.0, 1.0
        self.ovp, self.ocp, self.opp, self.otp, self.lvp = 30.0, 5.1, 150.0, 80.0, 5.0
        self.presets = [[5.0, 1.0] for _ in range(6)]
        self.brightness, self.volume, self.metering = 10, 10, 1
        self.output, self.prot, self.mode = False, 0, 1
        self.ah = self.wh = 0.0
        self.temp = 27.0
        self.online = False
        self.boot_requested = False
        self._parser = P.FrameParser(P.HDR_HOST)
        self._out = deque()
        self._lock = threading.Lock()
        self._t_last = time.time()
        self._t_fast = self._t_slow = 0.0
        self._last = {}

    # ---------------------------------------------------------- physics
    def _step(self):
        now = time.time()
        dt = min(now - self._t_last, 1.0)
        self._t_last = now
        if self.output:
            v_cv = min(self.vset, max(self.vin - 0.2, 0.0))
            i = v_cv / self.load if self.load > 0 else 99.0
            if i > self.iset:
                self.mode, i, v = 0, self.iset, self.iset * self.load
            else:
                self.mode, v = 1, v_cv
            self.vout, self.iout = v, i
            p = v * i
            if self.metering:
                self.ah += i * dt / 3600.0
                self.wh += p * dt / 3600.0
            self.temp = min(95.0, self.temp + dt * (p / 150.0 * 2.0 - 0.02 * (self.temp - 27.0)))
            for code, bad in ((1, v > self.ovp), (2, i > self.ocp), (3, p > self.opp), (4, self.temp > self.otp)):
                if bad:
                    self.prot, self.output = code, False
                    break
        else:
            self.vout, self.iout, self.mode = 0.0, 0.0, 1
            self.temp = max(27.0, self.temp - dt * 0.05 * (self.temp - 27.0))

    # ---------------------------------------------------------- frames
    def _send(self, item, data: bytes):
        self._out.append(P.build(P.CMD_READ, item, data, header=P.HDR_DEV))

    def _f(self, item, v): self._send(item, struct.pack('<f', v))
    def _b(self, item, v): self._send(item, bytes((int(v) & 0xFF,)))

    def _all(self) -> P.AllData:
        return P.AllData(vin=self.vin, vset=self.vset, iset=self.iset, vout=self.vout, iout=self.iout,
                         pout=self.vout * self.iout, temp=self.temp,
                         presets=[tuple(p) for p in self.presets], ovp=self.ovp, ocp=self.ocp,
                         opp=self.opp, otp=self.otp, lvp=self.lvp, brightness=self.brightness,
                         volume=self.volume, metering=self.metering, capacity_ah=self.ah,
                         energy_wh=self.wh, output=int(self.output), protection=self.prot,
                         mode=self.mode, address=1, max_v=min(30.0, self.vin - 0.2), max_i=5.1,
                         max_ovp=31.0, max_ocp=5.1, max_opp=150.0, max_otp=99.0, max_lvp=30.0)

    def _read(self, item):
        f = {Item.VIN: self.vin, Item.VSET: self.vset, Item.ISET: self.iset, Item.TEMP: self.temp,
             Item.OVP: self.ovp, Item.OCP: self.ocp, Item.OPP: self.opp, Item.OTP: self.otp, Item.LVP: self.lvp,
             Item.CAPACITY: self.ah, Item.ENERGY: self.wh, Item.MAX_V: min(30.0, self.vin - 0.2),
             Item.MAX_I: 5.1, Item.MAX_OVP: 31.0, Item.MAX_OCP: 5.1, Item.MAX_OPP: 150.0,
             Item.MAX_OTP: 99.0, Item.MAX_LVP: 30.0}
        b = {Item.BRIGHTNESS: self.brightness, Item.VOLUME: self.volume, Item.METERING: self.metering,
             Item.OUTPUT: int(self.output), Item.PROTECTION: self.prot, Item.MODE: self.mode, Item.ADDRESS: 1}
        s = {Item.MODEL: 'JT-PSM01', Item.HW_VERSION: 'V1.0', Item.FW_VERSION: 'V1.0.0-RB' if self.rebuilt else 'V1.0'}
        if self.rebuilt:
            s[Item.FW_ID] = 'PSM01-rebuilt 1.0.0'
        if 0xC5 <= item <= 0xD0:
            k = item - 0xC5
            self._f(item, self.presets[k // 2][k & 1])
        elif item in f:
            self._f(item, f[item])
        elif item in b:
            self._b(item, b[item])
        elif item in s:
            self._send(item, s[item].encode())
        elif item == Item.OUTPUT_VIP:
            self._send(item, struct.pack('<3f', self.vout, self.iout, self.vout * self.iout))
        elif item == Item.ALL:
            self._send(item, self._all().pack())

    def _write(self, item, data: bytes):
        v = struct.unpack('<f', data)[0] if len(data) == 4 else data[0]
        clamp = lambda x, lo, hi: max(lo, min(hi, x))
        if 0xC5 <= item <= 0xD0:
            k = item - 0xC5
            self.presets[k // 2][k & 1] = float(v)
        elif item == Item.VSET: self.vset = clamp(float(v), 0, 30)
        elif item == Item.ISET: self.iset = clamp(float(v), 0, 5.1)
        elif item == Item.OVP: self.ovp = clamp(float(v), 0, 31)
        elif item == Item.OCP: self.ocp = clamp(float(v), 0, 5.1)
        elif item == Item.OPP: self.opp = clamp(float(v), 0, 150)
        elif item == Item.OTP: self.otp = clamp(float(v), 0, 99)
        elif item == Item.LVP: self.lvp = clamp(float(v), 5, 30)
        elif item == Item.BRIGHTNESS: self.brightness = clamp(int(v), 1, 14)
        elif item == Item.VOLUME: self.volume = clamp(int(v), 0, 14)
        elif item == Item.METERING:
            self.metering = 1 if v else 0
            if not v:
                self.ah = self.wh = 0.0
        elif item == Item.OUTPUT:
            if v and self.vin >= self.lvp:
                self.vset = min(self.vset, self.vin - 0.2)
                self.output, self.prot = True, 0
            else:
                self.output = False

    def handle(self, data: bytes):
        with self._lock:
            for fr in self._parser.feed(data):
                if fr.cmd == P.CMD_SESSION:
                    self.online = bool(fr.data and fr.data[0])
                    self._last = {}
                    continue
                if not self.online:
                    continue
                if fr.cmd == P.CMD_READ:
                    self._step()
                    self._read(fr.item)
                elif fr.cmd == P.CMD_WRITE:
                    self._write(fr.item, fr.data)
                elif fr.cmd == P.CMD_BOOT and fr.data and fr.data[0]:
                    self.boot_requested = True
                    self.online = False

    def poll(self):
        """Generate periodic/unsolicited reports (like proto_poll)."""
        with self._lock:
            self._step()
            if not self.online:
                return
            for item, val in ((Item.OUTPUT, int(self.output)), (Item.PROTECTION, self.prot), (Item.MODE, self.mode)):
                if self._last.get(item) != val:
                    self._last[item] = val
                    self._b(item, val)
            now = time.time()
            if now - self._t_fast >= 0.1:
                self._t_fast = now
                self._read(Item.OUTPUT_VIP)
            if now - self._t_slow >= 1.0:
                self._t_slow = now
                for it in (Item.VIN, Item.TEMP, Item.MAX_V, Item.MAX_I):
                    self._read(it)
                if self.metering:
                    self._read(Item.CAPACITY)
                    self._read(Item.ENERGY)

    def pending(self) -> bytes:
        with self._lock:
            out = b''.join(self._out)
            self._out.clear()
        return out

    # ---------------------------------------------------------- transport
    def transport(self) -> 'SimTransport':
        return SimTransport(self)


class SimTransport:
    """pyserial-like object connected to a :class:`SimulatedPSM01`."""

    def __init__(self, sim: SimulatedPSM01):
        self.sim = sim
        self.buf = bytearray()
        self.closed = False

    @property
    def in_waiting(self) -> int:
        self.sim.poll()
        self.buf.extend(self.sim.pending())
        return len(self.buf)

    def read(self, n: int = 1) -> bytes:
        if self.closed:
            raise OSError('closed')
        if not self.buf:
            time.sleep(0.01)
            _ = self.in_waiting
        out = bytes(self.buf[:n])
        del self.buf[:n]
        return out

    def write(self, data: bytes) -> int:
        if self.closed:
            raise OSError('closed')
        self.sim.handle(bytes(data))
        return len(data)

    def close(self):
        self.closed = True


def serve_pty(sim: SimulatedPSM01):
    """Expose the simulator on a pseudo terminal (POSIX only)."""
    import pty
    import select
    master, slave = pty.openpty()
    print('simulated JT-PSM01 on', os.ttyname(slave), flush=True)
    while True:
        r, _, _ = select.select([master], [], [], 0.05)
        if r:
            sim.handle(os.read(master, 1024))
        sim.poll()
        out = sim.pending()
        if out:
            os.write(master, out)


if __name__ == '__main__':
    import argparse
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--pty', action='store_true', help='serve on a pseudo terminal')
    ap.add_argument('--load', type=float, default=10.0)
    a = ap.parse_args()
    if a.pty:
        serve_pty(SimulatedPSM01(a.load))
