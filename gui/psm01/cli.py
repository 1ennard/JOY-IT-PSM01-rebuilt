"""Command line interface.

    python -m psm01 ports
    python -m psm01 status  [-p PORT]
    python -m psm01 set     [-p PORT] [--volt V] [--amp A] [--on | --off]
    python -m psm01 monitor [-p PORT] [--csv FILE] [--interval S]
    python -m psm01 flash   FIRMWARE.bin [-p PORT] [--drive PATH]
    python -m psm01 inspect FIRMWARE.bin
    python -m psm01 boot    [-p PORT]
"""
from __future__ import annotations

import argparse
import csv
import sys
import time

from . import flasher, protocol as P
from .device import PSM01, find_ports
from .protocol import Item


def _port(arg):
    if arg:
        return arg
    hits = [d for d, _, hit in find_ports() if hit]
    if not hits:
        sys.exit('no JT-PSM01 found (VID 2E3C PID 5740) - use -p PORT')
    return hits[0]


def cmd_ports(a):
    for dev, desc, hit in find_ports():
        print('%-20s %s%s' % (dev, desc, '   <- JT-PSM01' if hit else ''))


def cmd_status(a):
    with PSM01(_port(a.port)) as d:
        info = d.identify()
        s = d.refresh_all()
        print('model      %s  HW %s  FW %s%s' % (info['model'], info['hw'], info['fw'],
                                                 '  [%s]' % info['rebuilt'] if info['rebuilt'] else ''))
        print('input      %.2f V    temperature %.1f C' % (s.vin, s.temp))
        print('set-point  %.2f V  %.3f A' % (s.vset, s.iset))
        print('output     %s  %.3f V  %.4f A  %.3f W  mode %s  status %s'
              % ('ON' if s.output else 'off', s.vout, s.iout, s.pout, P.MODE_NAMES.get(s.mode),
                 P.PROTECTION_NAMES.get(s.protection)))
        print('limits     OVP %.2f V  OCP %.3f A  OPP %.1f W  OTP %.0f C  LVP %.2f V'
              % (s.ovp, s.ocp, s.opp, s.otp, s.lvp))
        print('meter      %.4f Ah  %.4f Wh (metering %s)' % (s.capacity_ah, s.energy_wh, 'on' if s.metering else 'off'))
        for g, (v, i) in enumerate(s.presets, 1):
            print('preset M%d  %.2f V  %.3f A' % (g, v, i))


def cmd_set(a):
    with PSM01(_port(a.port)) as d:
        if a.volt is not None:
            d.set_voltage(a.volt)
        if a.amp is not None:
            d.set_current(a.amp)
        if a.on:
            d.set_output(True)
        if a.off:
            d.set_output(False)
        time.sleep(0.3)
        v, i, p = d.measurements()
        print('%.3f V  %.4f A  %.3f W' % (v, i, p))


def cmd_monitor(a):
    with PSM01(_port(a.port)) as d:
        w = None
        if a.csv:
            fh = open(a.csv, 'w', newline='')
            w = csv.writer(fh)
            w.writerow(['unix_time', 'vout_V', 'iout_A', 'pout_W', 'vin_V', 'temp_C'])
        try:
            while True:
                v, i, p = d.measurements()
                row = (time.time(), v, i, p, d.get(Item.VIN, 0.0), d.get(Item.TEMP, 0.0))
                print('%8.3f V  %7.4f A  %8.3f W   in %6.2f V  %5.1f C' % row[1:])
                if w:
                    w.writerow(['%.3f' % row[0]] + ['%.4f' % x for x in row[1:]])
                time.sleep(a.interval)
        except KeyboardInterrupt:
            pass


def cmd_inspect(a):
    info = flasher.inspect_image(a.image)
    print(info.summary())
    return 0 if info.ok else 1


def cmd_flash(a):
    dev = None
    if not a.drive:
        try:
            dev = PSM01(_port(a.port)).open()
        except SystemExit:
            print('no device found - start the bootloader by hand (hold HOME while plugging in)')
    flasher.flash(a.image, device=dev, volume=a.drive)
    return 0


def cmd_boot(a):
    d = PSM01(_port(a.port)).open()
    d.enter_bootloader()
    print('device restarting into the USB bootloader - copy a .bin onto the new drive')


def main(argv=None):
    ap = argparse.ArgumentParser(prog='psm01', description='Joy-IT JT-PSM01 tools')
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('ports').set_defaults(fn=cmd_ports)
    for name, fn in (('status', cmd_status), ('boot', cmd_boot)):
        p = sub.add_parser(name)
        p.add_argument('-p', '--port')
        p.set_defaults(fn=fn)
    p = sub.add_parser('set')
    p.add_argument('-p', '--port')
    p.add_argument('--volt', type=float)
    p.add_argument('--amp', type=float)
    g = p.add_mutually_exclusive_group()
    g.add_argument('--on', action='store_true')
    g.add_argument('--off', action='store_true')
    p.set_defaults(fn=cmd_set)
    p = sub.add_parser('monitor')
    p.add_argument('-p', '--port')
    p.add_argument('--csv')
    p.add_argument('--interval', type=float, default=0.5)
    p.set_defaults(fn=cmd_monitor)
    p = sub.add_parser('inspect')
    p.add_argument('image')
    p.set_defaults(fn=cmd_inspect)
    p = sub.add_parser('flash')
    p.add_argument('image')
    p.add_argument('-p', '--port')
    p.add_argument('--drive', help='bootloader drive (skip auto detection)')
    p.set_defaults(fn=cmd_flash)
    a = ap.parse_args(argv)
    return a.fn(a) or 0


if __name__ == '__main__':
    sys.exit(main())
