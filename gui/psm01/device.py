"""High level access to a JT-PSM01 over its USB virtual COM port."""
from __future__ import annotations

import threading
import time
from typing import Callable, Dict, List, Optional, Tuple

from . import protocol as P
from .protocol import Item

USB_VID = 0x2E3C
USB_PID = 0x5740


def find_ports() -> List[Tuple[str, str, bool]]:
    """Return (device, description, looks_like_psm01) for every serial port."""
    try:
        from serial.tools import list_ports
    except ImportError:          # pyserial missing
        return []
    out = []
    for p in list_ports.comports():
        hit = (p.vid == USB_VID and p.pid == USB_PID)
        out.append((p.device, p.description or '', hit))
    out.sort(key=lambda t: (not t[2], t[0]))
    return out


class PSM01Error(Exception):
    pass


class PSM01:
    """Thread-safe client.  ``transport`` may be any object with ``read(n)``,
    ``write(b)``, ``close()`` and an ``in_waiting`` attribute (pyserial
    compatible) - the simulator provides one for tests and demo mode."""

    def __init__(self, port: Optional[str] = None, transport=None, baudrate: int = 115200):
        self.port = port
        self._t = transport
        self.baudrate = baudrate
        self._parser = P.FrameParser(P.HDR_DEV)
        self._lock = threading.RLock()
        self._cv = threading.Condition(self._lock)
        self._stop = threading.Event()
        self._rx_thread: Optional[threading.Thread] = None
        self.state: Dict[int, object] = {}
        self.stamp: Dict[int, float] = {}
        self.listeners: List[Callable[[int, object], None]] = []
        self.connected = False
        self.rx_errors = 0
        self.last_rx = 0.0

    # ------------------------------------------------------------ connection
    def open(self, timeout: float = 2.0) -> 'PSM01':
        if self._t is None:
            import serial
            self._t = serial.Serial(self.port, self.baudrate, timeout=0.05, write_timeout=1.0)
            try:
                self._t.rts = True
                self._t.dtr = True
            except Exception:
                pass
        self._stop.clear()
        self._rx_thread = threading.Thread(target=self._reader, name='psm01-rx', daemon=True)
        self._rx_thread.start()
        # same handshake as the Joy-IT software: session on, then ask the address
        self._send(P.build_session(True))
        addr = None
        for _ in range(3):
            addr = self.read(Item.ADDRESS, timeout=timeout / 3)
            if addr is not None:
                break
            self._send(P.build_session(True))
        if addr is None:
            self.close(send_offline=False)
            raise PSM01Error('no answer from device (is it a JT-PSM01?)')
        self.connected = True
        self.refresh_all()
        return self

    def close(self, send_offline: bool = True):
        if self._t is None:
            return
        try:
            if send_offline and self.connected:
                self._send(P.build_session(False))
                time.sleep(0.05)
        except Exception:
            pass
        self._stop.set()
        if self._rx_thread and self._rx_thread is not threading.current_thread():
            self._rx_thread.join(timeout=1.0)
        try:
            self._t.close()
        except Exception:
            pass
        self._t = None
        self.connected = False

    def __enter__(self):
        return self.open()

    def __exit__(self, *exc):
        self.close()

    # ------------------------------------------------------------ plumbing
    def _send(self, frame: bytes):
        with self._lock:
            if self._t is None:
                raise PSM01Error('not connected')
            self._t.write(frame)

    def _reader(self):
        while not self._stop.is_set():
            try:
                n = getattr(self._t, 'in_waiting', 0) or 1
                data = self._t.read(n)
            except Exception:
                self.connected = False
                self._notify(-1, 'disconnected')
                return
            if not data:
                continue
            self.last_rx = time.time()
            frames = self._parser.feed(data)
            self.rx_errors = self._parser.bad
            for fr in frames:
                try:
                    val = fr.value()
                except Exception:
                    continue
                self._store(fr.item, val)

    def _store(self, item: int, val):
        with self._cv:
            if item == Item.ALL:
                a: P.AllData = val
                upd = {Item.VIN: a.vin, Item.VSET: a.vset, Item.ISET: a.iset,
                       Item.OUTPUT_VIP: (a.vout, a.iout, a.pout), Item.TEMP: a.temp,
                       Item.OVP: a.ovp, Item.OCP: a.ocp, Item.OPP: a.opp, Item.OTP: a.otp, Item.LVP: a.lvp,
                       Item.BRIGHTNESS: a.brightness, Item.VOLUME: a.volume, Item.METERING: a.metering,
                       Item.CAPACITY: a.capacity_ah, Item.ENERGY: a.energy_wh, Item.OUTPUT: a.output,
                       Item.PROTECTION: a.protection, Item.MODE: a.mode, Item.ADDRESS: a.address,
                       Item.MAX_V: a.max_v, Item.MAX_I: a.max_i, Item.MAX_OVP: a.max_ovp,
                       Item.MAX_OCP: a.max_ocp, Item.MAX_OPP: a.max_opp, Item.MAX_OTP: a.max_otp,
                       Item.MAX_LVP: a.max_lvp}
                for g, (v, i) in enumerate(a.presets, start=1):
                    upd[P.preset_item(g, False)] = v
                    upd[P.preset_item(g, True)] = i
                upd[Item.ALL] = a
            else:
                upd = {item: val}
            now = time.time()
            for k, v in upd.items():
                self.state[int(k)] = v
                self.stamp[int(k)] = now
            self._cv.notify_all()
        for k, v in upd.items():
            self._notify(int(k), v)

    def _notify(self, item, val):
        for cb in list(self.listeners):
            try:
                cb(item, val)
            except Exception:
                pass

    # ------------------------------------------------------------ API
    def read(self, item: int, timeout: float = 1.0):
        """Request one item and wait for the answer (None on timeout)."""
        t0 = time.time()
        with self._cv:
            self._send(P.build_read(item))
            while True:
                if self.stamp.get(int(item), 0) >= t0:
                    return self.state[int(item)]
                left = timeout - (time.time() - t0)
                if left <= 0:
                    return None
                self._cv.wait(left)

    def get(self, item: int, default=None):
        with self._lock:
            return self.state.get(int(item), default)

    def write(self, item: int, value):
        if int(item) not in P.WRITABLE:
            raise PSM01Error('item 0x%02X is read-only' % int(item))
        self._send(P.build_write(item, value))
        with self._lock:                     # optimistic local update
            if int(item) != Item.OUTPUT:
                self.state[int(item)] = value

    def refresh_all(self, timeout: float = 1.0) -> Optional[P.AllData]:
        return self.read(Item.ALL, timeout)

    # convenience setters
    def set_voltage(self, v: float):   self.write(Item.VSET, v)
    def set_current(self, a: float):   self.write(Item.ISET, a)
    def set_output(self, on: bool):    self.write(Item.OUTPUT, 1 if on else 0)
    def set_ovp(self, v: float):       self.write(Item.OVP, v)
    def set_ocp(self, a: float):       self.write(Item.OCP, a)
    def set_opp(self, w: float):       self.write(Item.OPP, w)
    def set_otp(self, c: float):       self.write(Item.OTP, c)
    def set_lvp(self, v: float):       self.write(Item.LVP, v)
    def set_brightness(self, lvl: int): self.write(Item.BRIGHTNESS, max(1, min(14, int(lvl))))
    def set_volume(self, lvl: int):    self.write(Item.VOLUME, max(0, min(14, int(lvl))))
    def set_metering(self, on: bool):  self.write(Item.METERING, 1 if on else 0)

    def set_preset(self, group: int, volts: float, amps: float):
        self.write(P.preset_item(group, False), volts)
        self.write(P.preset_item(group, True), amps)

    def recall_preset(self, group: int):
        a = self.get(P.preset_item(group, False))
        i = self.get(P.preset_item(group, True))
        if a is None or i is None:
            raise PSM01Error('preset %d unknown, refresh first' % group)
        self.set_voltage(a)
        self.set_current(i)

    def measurements(self) -> Tuple[float, float, float]:
        return tuple(self.get(Item.OUTPUT_VIP, (0.0, 0.0, 0.0)))

    def identify(self) -> Dict[str, Optional[str]]:
        info = {'model': self.read(Item.MODEL, 0.5), 'hw': self.read(Item.HW_VERSION, 0.5),
                'fw': self.read(Item.FW_VERSION, 0.5)}
        info['rebuilt'] = self.read(Item.FW_ID, 0.5)      # None on stock firmware
        return info

    def enter_bootloader(self):
        """Ask the firmware to reboot into the USB mass-storage bootloader.

        Same frame the Joy-IT software sends from its "BOOT" button: the
        firmware sets the update flag in its settings page and resets."""
        self._send(P.build_session(True))
        time.sleep(0.05)
        self._send(P.build_boot())
        time.sleep(0.2)
        self.close(send_offline=False)
