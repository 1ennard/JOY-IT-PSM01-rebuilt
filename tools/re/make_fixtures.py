#!/usr/bin/env python3
"""Regenerate firmware/test/fixtures from the stock firmware.

Executes the original V1.0.1 code under Unicorn:
  * settings_save (0x0800B008) with the stock defaults -> the exact 200
    halfword settings record (stock_default_record.bin)
  * set_vset_pwm / set_iset_pwm (0x0801510C / 0x0801505C) for a set of
    values -> stock_setpoint_pwm.csv

usage: make_fixtures.py STOCK.bin OUTDIR
The stock RAM defaults are obtained by booting the image in psm01_emu.
"""
import os
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R2, UC_ARM_REG_SP, UC_ARM_REG_LR

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import psm01_emu  # noqa: E402

BASE = 0x08007800


def main():
    img = open(sys.argv[1], 'rb').read()
    out = sys.argv[2]
    board = psm01_emu.Board(img)                 # cold boot with erased settings
    board.run(5_000_000)
    ram = bytes(board.mu.mem_read(0x20000000, 0x8000))

    def mk():
        mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        mu.mem_map(0x08000000, 0x40000)
        mu.mem_write(BASE, img)
        mu.mem_write(0x08000000, b'\xfe\xe7')
        mu.mem_map(0x20000000, 0x10000)
        mu.mem_write(0x20000000, ram)
        mu.mem_map(0x40000000, 0x30000)
        mu.reg_write(UC_ARM_REG_SP, 0x2000F000)
        mu.reg_write(UC_ARM_REG_LR, 0x08000001)
        return mu

    mu = mk()
    mu.mem_write(0x20000588, b'\0')
    mu.mem_write(0x2000000C, b'\0')
    mu.emu_start(0x0800B009, 0x0800B2E4, count=2_000_000)       # stop before the flash write
    open(os.path.join(out, 'stock_default_record.bin'), 'wb').write(bytes(mu.mem_read(0x20004570, 400)))

    def counts(fn, val):
        mu = mk()
        got = []

        def hk(uc, addr, size, ud):
            got.append(uc.reg_read(UC_ARM_REG_R2))
            uc.emu_stop()
        mu.hook_add(UC_HOOK_CODE, hk, begin=0x0801B368, end=0x0801B369)   # tmr_channel_value_set
        mu.reg_write(UC_ARM_REG_R0, struct.unpack('<I', struct.pack('<f', val))[0])
        mu.emu_start(fn | 1, 0x08000000, count=200_000)
        return got[0]

    with open(os.path.join(out, 'stock_setpoint_pwm.csv'), 'w') as f:
        f.write('kind,value,counts\n')
        for v in [0, 0.01, 0.5, 1, 1.234, 3.3, 4.99, 5, 5.01, 9.87, 12, 14.99, 15, 15.01, 20, 24.5, 29.99, 30]:
            f.write('V,%r,%d\n' % (v, counts(0x0801510C, v)))
        for a in [0, 0.001, 0.05, 0.1, 0.5, 1, 1.5, 1.999, 2, 2.5, 2.999, 3, 3.5, 4, 4.5, 5, 5.1]:
            f.write('I,%r,%d\n' % (a, counts(0x0801505C, a)))
    print('fixtures written to', out)


if __name__ == '__main__':
    main()
