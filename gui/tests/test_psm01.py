"""Tests for the PC tools (no hardware needed)."""
import os
import struct
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))

from psm01 import protocol as P, flasher                     # noqa: E402
from psm01.device import PSM01                               # noqa: E402
from psm01.protocol import Item                              # noqa: E402
from psm01.simulator import SimulatedPSM01                   # noqa: E402

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')


def test_pc_software_frames():
    # byte-exact frames of the Joy-IT Windows software (Command.cs)
    assert P.build_session(True) == bytes.fromhex('F1C1000101' '02')
    assert P.build_session(False) == bytes.fromhex('F1C1000100' '01')
    assert P.build_read(Item.ALL) == bytes.fromhex('F1A1FF0100' '00')
    assert P.build_read(Item.ADDRESS) == bytes.fromhex('F1A1E10100' 'E2')
    assert P.build_write(Item.OUTPUT, 1) == bytes.fromhex('F1B1DB0101' 'DD')
    assert P.build_boot() == bytes.fromhex('F1C0000101' '02')
    # the example in Joy-IT's protocol PDF (F0 A1 C0 04 41 40 00 00 45) has a
    # valid checksum but prints the float MSB-first (12.0 V).  Firmware and
    # PC software both use little endian, so the same value on the wire is:
    fr = P.FrameParser().feed(bytes.fromhex('F0A1C00441400000' '45'))
    assert len(fr) == 1 and fr[0].item == Item.VIN
    assert struct.unpack('>f', fr[0].data)[0] == 12.0
    wire = P.build(P.CMD_READ, Item.VIN, struct.pack('<f', 12.0), header=P.HDR_DEV)
    assert wire == bytes.fromhex('F0A1C0040000404145')
    assert P.FrameParser().feed(wire)[0].value() == 12.0


def test_parser_resync_and_split():
    good = P.build(P.CMD_READ, Item.VSET, struct.pack('<f', 12.5), header=P.HDR_DEV)
    bad = bytearray(good)
    bad[-1] ^= 0xFF
    stream = b'\x00\x13' + bytes(bad) + good
    p = P.FrameParser()
    frames = []
    for k in range(0, len(stream), 3):
        frames += p.feed(stream[k:k + 3])
    assert [f.value() for f in frames] == [12.5]


def test_all_data_roundtrip():
    a = P.AllData(vin=20, vset=5, iset=1, presets=[(1, 2)] * 6, brightness=7, address=1, max_v=19.8)
    b = P.AllData.parse(a.pack())
    assert b.vin == 20 and b.presets[3] == (1.0, 2.0) and b.brightness == 7 and abs(b.max_v - 19.8) < 1e-5


def test_device_against_simulator():
    sim = SimulatedPSM01(load_ohm=10.0, vin=24.0)
    d = PSM01(transport=sim.transport()).open()
    try:
        info = d.identify()
        assert info['model'] == 'JT-PSM01' and info['rebuilt'].startswith('PSM01-rebuilt')
        d.set_voltage(5.0)
        d.set_current(1.0)
        d.set_output(True)
        time.sleep(0.4)
        v, i, p = d.measurements()
        assert abs(v - 5.0) < 1e-3 and abs(i - 0.5) < 1e-3
        assert d.get(Item.MODE) == 1                        # CV
        d.set_current(0.2)                                  # forces CC on 10 ohm
        time.sleep(0.4)
        v, i, p = d.measurements()
        assert abs(i - 0.2) < 1e-3 and d.get(Item.MODE) == 0
        d.set_preset(3, 3.3, 0.5)
        a = d.refresh_all()
        assert a.presets[2] == (3.299999952316284, 0.5) and a.output == 1
    finally:
        d.close()
    assert not sim.online


def test_enter_bootloader_sends_stock_frames():
    sim = SimulatedPSM01()
    d = PSM01(transport=sim.transport()).open()
    d.enter_bootloader()
    assert sim.boot_requested


def test_image_inspection():
    built = os.path.join(ROOT, 'firmware', 'build', 'psm01-rebuilt.bin')
    if os.path.exists(built):
        info = flasher.inspect_image(built)
        assert info.ok and info.kind == 'rebuilt', info.summary()
    with tempfile.TemporaryDirectory() as td:
        bad = os.path.join(td, 'linked_at_0.bin')
        img = bytearray(0x1000)
        struct.pack_into('<II', img, 0, 0x20008000, 0x08000101)   # would overwrite the bootloader
        open(bad, 'wb').write(img)
        info = flasher.inspect_image(bad)
        assert not info.ok and any('bootloader' in e for e in info.errors)
        hexf = os.path.join(td, 'fw.hex')
        open(hexf, 'w').write(':020000040800F2\n' * 100)
        assert not flasher.inspect_image(hexf).ok


def test_copy_to_drive():
    with tempfile.TemporaryDirectory() as src, tempfile.TemporaryDirectory() as vol:
        fw = os.path.join(src, 'APP.bin')
        open(fw, 'wb').write(b'\x01' * 1000)
        dst = flasher.copy_image(fw, vol)
        assert open(dst, 'rb').read() == b'\x01' * 1000
