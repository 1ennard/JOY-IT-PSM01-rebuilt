#!/usr/bin/env python3
"""Board-level Unicorn emulator for JT-PSM01 application images.

Boots an image linked at 0x08007800 (stock or rebuilt), models the AT32F415
peripherals just enough to get through init, logs every MMIO write, decodes
the ST7789 SPI stream into a frame buffer and can save it as PNG.

  psm01_emu.py IMAGE.bin [--insns N] [--settings REC.bin] [--ms-addr HEX]
               [--png OUT.png] [--log OUT.log] [--json OUT.json]

--ms-addr: address of a millisecond counter that is advanced on every read
           (lets SysTick-based delays finish without interrupt emulation).
"""
import argparse
import collections
import json
import struct
import sys

from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS
from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_HOOK_CODE, UC_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_SP
from unicorn import arm_const as _ac

REGS = [getattr(_ac, 'UC_ARM_REG_R%d' % i) for i in range(13)] + [_ac.UC_ARM_REG_SP, _ac.UC_ARM_REG_LR, _ac.UC_ARM_REG_PC]

BASE = 0x08007800
SETTINGS = 0x0803FC00

PER = {0x40000000: 'TMR2', 0x40000400: 'TMR3', 0x40000800: 'TMR4', 0x40000C00: 'TMR5',
       0x40003000: 'WDT', 0x40004400: 'USART2', 0x40007000: 'PWC', 0x40010000: 'IOMUX',
       0x40010400: 'EXINT', 0x40010800: 'GPIOA', 0x40010C00: 'GPIOB', 0x40011000: 'GPIOC',
       0x40011C00: 'GPIOF', 0x40012400: 'ADC1', 0x40012C00: 'TMR1', 0x40013000: 'SPI1',
       0x40013800: 'USART1', 0x40014C00: 'TMR9', 0x40015000: 'TMR10', 0x40020000: 'DMA1',
       0x40020400: 'DMA2', 0x40021000: 'CRM', 0x40022000: 'FLASH'}


def pname(a):
    if 0x50000000 <= a < 0x50040000:
        return 'OTGFS+%#x' % (a - 0x50000000)
    if 0xE000E000 <= a < 0xE000F000:
        return 'SCS+%#x' % (a - 0xE000E000)
    b = a & ~0x3FF
    return '%s+%#x' % (PER.get(b, hex(b)), a - b)


class ST7789:
    """Tiny ST7789 model: CASET/RASET/RAMWR/MADCTL, 8-bit SPI, RGB565."""

    def __init__(self):
        self.w, self.h = 320, 240
        self.fb = bytearray(self.w * self.h * 3)
        self.cmd = None
        self.args = []
        self.x0 = self.y0 = 0
        self.x1, self.y1 = self.w - 1, self.h - 1
        self.x = self.y = 0
        self.hi = None
        self.init_seq = []
        self.pixels = 0

    def byte(self, b, dc):
        if dc == 0:
            self.cmd, self.args, self.hi = b, [], None
            if b == 0x2C:
                self.x, self.y = self.x0, self.y0
            if len(self.init_seq) < 400:
                self.init_seq.append(('C', b))
            return
        if len(self.init_seq) < 400 and self.cmd != 0x2C:
            self.init_seq.append(('D', b))
        if self.cmd == 0x2A:
            self.args.append(b)
            if len(self.args) == 4:
                self.x0 = (self.args[0] << 8) | self.args[1]
                self.x1 = (self.args[2] << 8) | self.args[3]
        elif self.cmd == 0x2B:
            self.args.append(b)
            if len(self.args) == 4:
                self.y0 = (self.args[0] << 8) | self.args[1]
                self.y1 = (self.args[2] << 8) | self.args[3]
        elif self.cmd == 0x2C:
            if self.hi is None:
                self.hi = b
                return
            c = (self.hi << 8) | b
            self.hi = None
            if self.x < self.w and self.y < self.h:
                o = (self.y * self.w + self.x) * 3
                self.fb[o:o + 3] = bytes(((c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3))
            self.pixels += 1
            self.x += 1
            if self.x > self.x1:
                self.x = self.x0
                self.y += 1
                if self.y > self.y1:
                    self.y = self.y0

    def save_png(self, path):
        from PIL import Image
        Image.frombytes('RGB', (self.w, self.h), bytes(self.fb)).resize((640, 480)).save(path)


class Board:
    def __init__(self, image, settings=None, ms_addr=None):
        self.img = image
        mu = self.mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        mu.mem_map(0x08000000, 0x40000)
        mu.mem_write(0x08000000, b'\xff' * 0x40000)
        mu.mem_write(BASE, image)
        if settings:
            mu.mem_write(SETTINGS, settings)
        mu.mem_map(0x00000000, 0x40000)
        mu.mem_map(0x1FFF0000, 0x10000)
        mu.mem_map(0x20000000, 0x10000)
        # native MMIO callbacks: memory hooks inside Thumb IT blocks corrupt
        # Unicorn's IT state (skipped TBB etc.), mmio_map does not.
        for lo, size in ((0x40000000, 0x30000), (0x42000000, 0x2000000), (0x50000000, 0x40000),
                         (0xE000E000, 0x1000)):
            mu.mmio_map(lo, size,
                        lambda uc, off, sz, ud, lo=lo: self._read(lo + off, sz), None,
                        lambda uc, off, sz, val, ud, lo=lo: self._write(lo + off, sz, val), None)
        mu.mem_map(0xE0000000, 0xE000)              # rest of the PPB as plain RAM
        mu.mem_map(0xE000F000, 0xF1000)
        self.shadow = collections.defaultdict(int)
        # reset values that matter
        for port in (0x40010800, 0x40010C00, 0x40011000, 0x40011C00):
            self.shadow[port] = 0x44444444
            self.shadow[port + 4] = 0x44444444
        self.inputs = {0x40010808: 0xFFFF, 0x40010C08: 0xFFFF & ~0, 0x40011008: 0x9FFF, 0x40011C08: 0x0000}
        self.log = []
        self.lcd = ST7789()
        self.ms_addr = ms_addr
        self.ms = 0
        self.glitches = []
        self.icount = 0
        if ms_addr:
            mu.hook_add(UC_HOOK_MEM_READ, self._ms_read, begin=ms_addr, end=ms_addr + 3)
        mu.hook_add(UC_HOOK_CODE, self._code)

    # ---- hooks ---------------------------------------------------------
    def _ms_read(self, uc, access, addr, size, value, ud):
        self.ms += 1
        uc.mem_write(self.ms_addr, struct.pack('<I', self.ms))

    def _code(self, uc, addr, size, ud):
        self.icount += 1
        # Unicorn mis-executes Thumb-2 TBB/TBH (falls through into the table)
        # in this configuration; emulate them here.
        if size == 4:
            h1, h2 = struct.unpack('<HH', bytes(uc.mem_read(addr, 4)))
            if h1 == 0xE8DF and (h2 & 0xFFE0) == 0xF000:
                rm = h2 & 0xF
                idx = uc.reg_read(REGS[rm])
                base = addr + 4
                if h2 & 0x10:
                    off = struct.unpack('<H', bytes(uc.mem_read(base + 2 * idx, 2)))[0]
                else:
                    off = uc.mem_read(base + idx, 1)[0]
                uc.reg_write(UC_ARM_REG_PC, (base + 2 * off) | 1)

    def _special(self, a, v):
        n = pname(a)
        if n == 'CRM+0x0':
            return v | (1 << 1) | (1 << 17) | (1 << 25)
        if n == 'CRM+0x4':
            return (v & ~0xC) | ((v & 3) << 2)
        if n == 'FLASH+0xc':
            return (v & ~1) | 0x20
        if n == 'SPI1+0x8':
            return 0x3          # TDBE | RDBF, never busy
        if n == 'USART1+0x0':
            return 0xC0
        if n == 'ADC1+0x8':
            return v & ~0xC
        if n == 'SCS+0x10':
            return v | (1 << 16)
        if n == 'OTGFS+0x10':
            return (v | (1 << 31)) & ~0x31
        if a in self.inputs:
            return self.inputs[a]
        return v

    def _read(self, addr, size):
        if 0x42000000 <= addr < 0x44000000:
            off = addr - 0x42000000
            word, bit = 0x40000000 + ((off // 32) & ~3), (off // 4) % 32
            return (self._special(word, self.shadow[word]) >> bit) & 1
        a4 = addr & ~3
        v = self._special(a4, self.shadow[a4]) & 0xFFFFFFFF
        sh = (addr & 3) * 8
        return (v >> sh) & ((1 << (size * 8)) - 1)

    def _write(self, addr, size, value):
        pc = self.mu.reg_read(UC_ARM_REG_PC)
        if 0x42000000 <= addr < 0x44000000:
            off = addr - 0x42000000
            word, bit = 0x40000000 + ((off // 32) & ~3), (off // 4) % 32
            v = self.shadow[word]
            self.shadow[word] = (v | (1 << bit)) if value & 1 else (v & ~(1 << bit))
            self.log.append((pc, word, self.shadow[word], 4))
            return
        a4 = addr & ~3
        sh = (addr & 3) * 8
        mask = ((1 << (size * 8)) - 1) << sh
        n = pname(a4)
        if n.startswith('GPIO') and (n.endswith('+0x10') or n.endswith('+0x14')):
            odr = a4 - (0x10 if n.endswith('+0x10') else 0x14) + 0xC
            v = self.shadow[odr]
            if n.endswith('+0x10'):
                v = (v | (value & 0xFFFF)) & ~((value >> 16) & 0xFFFF)
            else:
                v &= ~(value & 0xFFFF)
            self.shadow[odr] = v
        else:
            self.shadow[a4] = (self.shadow[a4] & ~mask) | ((value << sh) & mask)
        if self.shadow[0x40010C0C] & (3 << 11):
            self.glitches.append((pc, self.shadow[0x40010C0C]))
        if n == 'SPI1+0xc':
            dc = (self.shadow[0x40010C0C] >> 10) & 1
            self.lcd.byte(value & 0xFF, dc)
            return
        self.log.append((pc, addr, value, size))

    def run(self, insns):
        sp, rst = struct.unpack_from('<II', self.img, 0)
        self.mu.reg_write(UC_ARM_REG_SP, sp)
        err = None
        try:
            self.mu.emu_start(rst, 0xFFFFFFFF, count=insns)
        except UcError as e:
            err = '%s at pc=%#x' % (e, self.mu.reg_read(UC_ARM_REG_PC))
        return err

    def final_regs(self):
        keep = {}
        for k, v in self.shadow.items():
            n = pname(k)
            if n.split('+')[0] in ('GPIOA', 'GPIOB', 'GPIOC', 'GPIOF', 'TMR1', 'TMR2', 'TMR4', 'TMR9',
                                   'TMR10', 'ADC1', 'SPI1', 'IOMUX', 'EXINT'):
                keep[n] = v
        return keep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('image')
    ap.add_argument('--insns', type=int, default=20_000_000)
    ap.add_argument('--settings')
    ap.add_argument('--ms-addr', type=lambda s: int(s, 0))
    ap.add_argument('--png')
    ap.add_argument('--log')
    ap.add_argument('--json')
    a = ap.parse_args()
    img = open(a.image, 'rb').read()
    rec = open(a.settings, 'rb').read() if a.settings else None
    b = Board(img, rec, a.ms_addr)
    err = b.run(a.insns)
    print('executed %d instructions%s' % (b.icount, ', stopped: ' + err if err else ''))
    print('LCD pixels written: %d' % b.lcd.pixels)
    print('power path glitches (PB11/PB12 high): %d' % len(b.glitches))
    if a.png:
        b.lcd.save_png(a.png)
        print('screen ->', a.png)
    if a.log:
        with open(a.log, 'w') as f:
            for pc, addr, val, size in b.log:
                f.write('pc=%08x %-14s = %08x (%d)\n' % (pc, pname(addr), val, size))
    if a.json:
        json.dump({'regs': b.final_regs(), 'lcd_init': b.lcd.init_seq[:120],
                   'glitches': b.glitches, 'icount': b.icount, 'error': err}, open(a.json, 'w'), indent=1)


if __name__ == '__main__':
    sys.exit(main())
