#!/usr/bin/env python3
"""Regenerate firmware/test/fixtures from the stock firmware.

Executes the original V1.0.1 code under Unicorn:
  * settings_save (0x0800B008) with the stock defaults -> the exact 200
    halfword settings record (stock_default_record.bin)
  * set_vset_pwm / set_iset_pwm (0x0801510C / 0x0801505C) for a set of
    values -> stock_setpoint_pwm.csv
  * a cold boot in psm01_emu: ST7789 init sequence up to DISPON and the
    configuration registers in REF_REGS -> stock_boot_reference.json

Nothing produced here is committed: firmware/test/fixtures/ is gitignored
and rebuilt by `make -C firmware fixtures` from the official image that
tools/re/fetch_artifacts.sh downloads.

usage: make_fixtures.py STOCK.bin OUTDIR
The stock RAM defaults are obtained by booting the image in psm01_emu.
"""
import json
import os
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R2, UC_ARM_REG_SP, UC_ARM_REG_LR

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import psm01_emu  # noqa: E402

BASE = 0x08007800

# configuration registers compared by firmware/test/emu_smoke.py (data,
# status and self-clearing registers are left out on purpose)
REF_REGS = (
    ['ADC1+0x4', 'ADC1+0x10', 'ADC1+0x2c', 'ADC1+0x34',
     'GPIOA+0x0', 'GPIOA+0x4', 'GPIOB+0x0', 'GPIOB+0x4', 'GPIOC+0x4', 'GPIOF+0x0',
     'IOMUX+0x14', 'IOMUX+0x20', 'IOMUX+0x30', 'SPI1+0x0']
    + ['%s+%#x' % (t, o) for t in ('TMR1', 'TMR10', 'TMR2', 'TMR4', 'TMR9')
       for o in (0x0, 0x14, 0x18, 0x20, 0x28, 0x2c, 0x44)]
    + ['TMR1+0x34', 'TMR10+0x34', 'TMR2+0x38', 'TMR4+0x1c', 'TMR4+0x34', 'TMR4+0x40',
       'TMR9+0x34', 'TMR9+0x38'])


def main():
    img = open(sys.argv[1], 'rb').read()
    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    board = psm01_emu.Board(img)                 # cold boot with erased settings
    board.run(5_000_000)
    ram = bytes(board.mu.mem_read(0x20000000, 0x8000))

    ref = psm01_emu.Board(img)
    err = ref.run(20_000_000)
    if err:
        sys.exit('stock boot failed: %s' % err)
    init = []
    for t in ref.lcd.init_seq:
        init.append(list(t))
        if t[0] == 'C' and t[1] == 0x29:            # DISPON
            break
    regs = ref.final_regs()
    with open(os.path.join(out, 'stock_boot_reference.json'), 'w') as f:
        json.dump({'lcd_init_until_dispon': init,
                   'registers': {k: regs.get(k, 0) for k in sorted(REF_REGS)},
                   'source': 'stock JT-PSM01 V1.0.1 booted in tools/re/psm01_emu.py'}, f, indent=1)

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
    print('fixtures (3 files) written to', out)


if __name__ == '__main__':
    main()
