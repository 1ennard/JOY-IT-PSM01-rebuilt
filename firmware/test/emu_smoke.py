#!/usr/bin/env python3
"""Boot the built ARM image in the board emulator and compare it with the
stock firmware's hardware set-up (fixtures/stock_boot_reference.json).

    python3 emu_smoke.py ../build/psm01-rebuilt.elf ../build/psm01-rebuilt.bin

Checks: boots without faults, reaches the main loop, draws to the LCD,
never drives the converter enable / output switch during boot, sends the
identical ST7789 init sequence and programs the same pin/timer/ADC/SPI
configuration as the original.  Needs: pip install unicorn pillow
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'tools', 're'))
import psm01_emu  # noqa: E402

# registers that legitimately differ: one-shot/self-clearing bits and
# timer CTRL2 which the stock code does not write on every timer
IGNORE = {'ADC1+0x8', 'TMR1+0x4'}


def main():
    elf, binf = sys.argv[1], sys.argv[2]
    nm = subprocess.run(['arm-none-eabi-nm', elf], capture_output=True, text=True).stdout
    ms = next(int(l.split()[0], 16) for l in nm.splitlines() if l.endswith(' s_ms'))
    ref = json.load(open(os.path.join(HERE, 'fixtures', 'stock_boot_reference.json')))
    rec = open(os.path.join(HERE, 'fixtures', 'stock_default_record.bin'), 'rb').read()
    b = psm01_emu.Board(open(binf, 'rb').read(), rec, ms)
    err = b.run(30_000_000)
    fails = []
    if err:
        fails.append('emulation stopped: %s' % err)
    if b.glitches:
        fails.append('power path driven during boot: %r' % b.glitches[:3])
    if b.lcd.pixels < 76800:
        fails.append('LCD not cleared/drawn (%d px)' % b.lcd.pixels)
    init = []
    for t in b.lcd.init_seq:
        init.append(list(t))
        if t[0] == 'C' and t[1] == 0x29:
            break
    if init != ref['lcd_init_until_dispon']:
        fails.append('ST7789 init sequence differs from stock')
    regs = b.final_regs()
    for k, v in sorted(ref['registers'].items()):
        if k in IGNORE:
            continue
        if regs.get(k, 0) != v:
            fails.append('%s: stock 0x%X, rebuilt 0x%X' % (k, v, regs.get(k, 0)))
    print('executed %d instructions, %d LCD pixels' % (b.icount, b.lcd.pixels))
    for f in fails:
        print('FAIL', f)
    print('emulator smoke test:', 'FAILED' if fails else 'passed (%d registers compared)' % len(ref['registers']))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
