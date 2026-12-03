"""JT-PSM01 serial protocol (USB CDC, VID 2E3C / PID 5740).

Frame layout (both directions)::

    header cmd item len data[len] chk      chk = (item + len + sum(data)) & 0xFF

host -> device header 0xF1, device -> host header 0xF0.  Floats are IEEE-754
little endian.  Recovered from the Joy-IT PC software and the stock firmware;
see docs/protocol.md for the full table.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass, field
from enum import IntEnum
from typing import Dict, List, Optional, Tuple, Union

HDR_HOST = 0xF1
HDR_DEV = 0xF0

CMD_READ = 0xA1
CMD_BAUD = 0xB0
CMD_WRITE = 0xB1
CMD_BOOT = 0xC0
CMD_SESSION = 0xC1


class Item(IntEnum):
    VIN = 0xC0
    VSET = 0xC1
    ISET = 0xC2
    OUTPUT_VIP = 0xC3
    TEMP = 0xC4
    PRESET1_V = 0xC5
    PRESET1_I = 0xC6
    PRESET6_I = 0xD0
    OVP = 0xD1
    OCP = 0xD2
    OPP = 0xD3
    OTP = 0xD4
    LVP = 0xD5
    BRIGHTNESS = 0xD6
    VOLUME = 0xD7
    METERING = 0xD8
    CAPACITY = 0xD9
    ENERGY = 0xDA
    OUTPUT = 0xDB
    PROTECTION = 0xDC
    MODE = 0xDD
    MODEL = 0xDE
    HW_VERSION = 0xDF
    FW_VERSION = 0xE0
    ADDRESS = 0xE1
    MAX_V = 0xE2
    MAX_I = 0xE3
    MAX_OVP = 0xE4
    MAX_OCP = 0xE5
    MAX_OPP = 0xE6
    MAX_OTP = 0xE7
    MAX_LVP = 0xE8
    FW_ID = 0xE9          # PSM01-rebuilt extension
    CALIBRATION = 0xEA    # PSM01-rebuilt extension
    ALL = 0xFF


BYTE_ITEMS = {Item.BRIGHTNESS, Item.VOLUME, Item.METERING, Item.OUTPUT, Item.PROTECTION,
              Item.MODE, Item.ADDRESS}
STRING_ITEMS = {Item.MODEL, Item.HW_VERSION, Item.FW_VERSION, Item.FW_ID}
WRITABLE = ({Item.VSET, Item.ISET, Item.OVP, Item.OCP, Item.OPP, Item.OTP, Item.LVP,
             Item.BRIGHTNESS, Item.VOLUME, Item.METERING, Item.OUTPUT}
            | set(range(0xC5, 0xD1)))

PROTECTION_NAMES = {0: 'OK', 1: 'OVP', 2: 'OCP', 3: 'OPP', 4: 'OTP', 5: 'LVP', 6: 'REP'}
MODE_NAMES = {0: 'CC', 1: 'CV'}
ALL_LEN = 139


def preset_item(group: int, current: bool) -> int:
    """Data item for preset ``group`` (1..6) voltage or current."""
    if not 1 <= group <= 6:
        raise ValueError('group must be 1..6')
    return 0xC5 + 2 * (group - 1) + (1 if current else 0)


def checksum(item: int, data: bytes) -> int:
    return (item + len(data) + sum(data)) & 0xFF


def build(cmd: int, item: int, data: bytes = b'\x00', header: int = HDR_HOST) -> bytes:
    if len(data) > 255:
        raise ValueError('payload too long')
    return bytes((header, cmd, item & 0xFF, len(data))) + bytes(data) + bytes((checksum(item, data),))


def build_read(item: int) -> bytes:
    return build(CMD_READ, item, b'\x00')


def build_write(item: int, value: Union[int, float]) -> bytes:
    if int(item) in BYTE_ITEMS:
        return build(CMD_WRITE, item, bytes((int(value) & 0xFF,)))
    return build(CMD_WRITE, item, struct.pack('<f', float(value)))


def build_session(online: bool) -> bytes:
    return build(CMD_SESSION, 0, b'\x01' if online else b'\x00')


def build_boot() -> bytes:
    return build(CMD_BOOT, 0, b'\x01')


@dataclass
class Frame:
    header: int
    cmd: int
    item: int
    data: bytes

    def value(self):
        return decode_value(self.item, self.data)


def decode_value(item: int, data: bytes):
    if item == Item.ALL:
        return AllData.parse(data)
    if item == Item.OUTPUT_VIP and len(data) >= 12:
        return struct.unpack('<3f', data[:12])
    if item == Item.CALIBRATION and len(data) >= 96:
        return Calibration.parse(data)
    if item in STRING_ITEMS:
        return data.decode('latin-1', 'replace')
    if len(data) == 1:
        return data[0]
    if len(data) == 4:
        return struct.unpack('<f', data)[0]
    return data


class FrameParser:
    """Incremental frame parser with header resynchronisation."""

    def __init__(self, header: int = HDR_DEV):
        self.header = header
        self.buf = bytearray()
        self.bad = 0

    def feed(self, data: bytes) -> List[Frame]:
        self.buf.extend(data)
        out: List[Frame] = []
        while True:
            try:
                start = self.buf.index(self.header)
            except ValueError:
                self.bad += len(self.buf)
                self.buf.clear()
                return out
            if start:
                self.bad += start
                del self.buf[:start]
            if len(self.buf) < 4:
                return out
            need = 5 + self.buf[3]
            if len(self.buf) < need:
                return out
            item, payload, chk = self.buf[2], bytes(self.buf[4:need - 1]), self.buf[need - 1]
            if checksum(item, payload) == chk:
                out.append(Frame(self.buf[0], self.buf[1], item, payload))
                del self.buf[:need]
            else:
                self.bad += 1
                del self.buf[:1]          # resync on the next header byte


@dataclass
class AllData:
    vin: float = 0.0
    vset: float = 0.0
    iset: float = 0.0
    vout: float = 0.0
    iout: float = 0.0
    pout: float = 0.0
    temp: float = 0.0
    presets: List[Tuple[float, float]] = field(default_factory=list)
    ovp: float = 0.0
    ocp: float = 0.0
    opp: float = 0.0
    otp: float = 0.0
    lvp: float = 0.0
    brightness: int = 0
    volume: int = 0
    metering: int = 0
    capacity_ah: float = 0.0
    energy_wh: float = 0.0
    output: int = 0
    protection: int = 0
    mode: int = 0
    address: int = 0
    max_v: float = 0.0
    max_i: float = 0.0
    max_ovp: float = 0.0
    max_ocp: float = 0.0
    max_opp: float = 0.0
    max_otp: float = 0.0
    max_lvp: float = 0.0

    @classmethod
    def parse(cls, d: bytes) -> 'AllData':
        if len(d) < ALL_LEN:
            raise ValueError('ALL frame too short: %d' % len(d))
        f = lambda o: struct.unpack_from('<f', d, o)[0]
        a = cls(vin=f(0), vset=f(4), iset=f(8), vout=f(12), iout=f(16), pout=f(20), temp=f(24))
        a.presets = [(f(28 + 8 * g), f(32 + 8 * g)) for g in range(6)]
        a.ovp, a.ocp, a.opp, a.otp, a.lvp = f(76), f(80), f(84), f(88), f(92)
        a.brightness, a.volume, a.metering = d[96], d[97], d[98]
        a.capacity_ah, a.energy_wh = f(99), f(103)
        a.output, a.protection, a.mode, a.address = d[107], d[108], d[109], d[110]
        a.max_v, a.max_i = f(111), f(115)
        a.max_ovp, a.max_ocp, a.max_opp, a.max_otp, a.max_lvp = f(119), f(123), f(127), f(131), f(135)
        return a

    def pack(self) -> bytes:
        b = struct.pack('<7f', self.vin, self.vset, self.iset, self.vout, self.iout, self.pout, self.temp)
        pr = list(self.presets) + [(0.0, 0.0)] * (6 - len(self.presets))
        for v, i in pr[:6]:
            b += struct.pack('<2f', v, i)
        b += struct.pack('<5f', self.ovp, self.ocp, self.opp, self.otp, self.lvp)
        b += bytes((self.brightness, self.volume, self.metering))
        b += struct.pack('<2f', self.capacity_ah, self.energy_wh)
        b += bytes((self.output, self.protection, self.mode, self.address))
        b += struct.pack('<7f', self.max_v, self.max_i, self.max_ovp, self.max_ocp, self.max_opp,
                         self.max_otp, self.max_lvp)
        assert len(b) == ALL_LEN
        return b


@dataclass
class Calibration:
    vout_meas: List[Tuple[float, float]]
    vset_pwm: List[Tuple[float, float]]
    iout_meas: List[Tuple[float, float]]
    iset_pwm: List[Tuple[float, float]]

    @classmethod
    def parse(cls, d: bytes) -> 'Calibration':
        v = struct.unpack_from('<24f', d, 0)
        pairs = [(v[i], v[i + 1]) for i in range(0, 24, 2)]
        return cls(pairs[0:3], pairs[3:6], pairs[6:9], pairs[9:12])


def describe(frame: Frame) -> str:
    try:
        name = Item(frame.item).name
    except ValueError:
        name = '0x%02X' % frame.item
    return '%s %s' % (name, frame.value())
