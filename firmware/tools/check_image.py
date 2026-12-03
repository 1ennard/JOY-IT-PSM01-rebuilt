#!/usr/bin/env python3
"""Sanity-check a JT-PSM01 application image before it is flashed.

The stock USB bootloader expects a raw binary linked at 0x08007800 with a
Cortex-M vector table at offset 0.  This refuses images that would brick the
application slot or overwrite the settings sector.
"""
import struct
import sys

APP_BASE = 0x08007800
APP_LIMIT = 0x0803F800          # settings sector starts here
RAM_LO, RAM_HI = 0x20000000, 0x20008000


def check(data):
    errors = []
    if len(data) < 0x200:
        errors.append('image too small (%d bytes)' % len(data))
        return errors
    if APP_BASE + len(data) > APP_LIMIT:
        errors.append('image too large: %d bytes, max %d' % (len(data), APP_LIMIT - APP_BASE))
    sp, reset = struct.unpack_from('<II', data, 0)
    if not (RAM_LO < sp <= RAM_HI) or sp & 3:
        errors.append('initial SP 0x%08X is not in SRAM' % sp)
    if not reset & 1:
        errors.append('reset vector 0x%08X is not a Thumb address' % reset)
    if not (APP_BASE <= (reset & ~1) < APP_BASE + len(data)):
        errors.append('reset vector 0x%08X outside image (linked for 0x%08X?)' % (reset, APP_BASE))
    for i in range(2, 16):
        v = struct.unpack_from('<I', data, i * 4)[0]
        if v and not (APP_BASE <= (v & ~1) < APP_BASE + len(data)):
            errors.append('exception vector %d = 0x%08X outside image' % (i, v))
            break
    return errors


def main():
    path = sys.argv[1]
    data = open(path, 'rb').read()
    errs = check(data)
    if errs:
        for e in errs:
            print('ERROR:', e)
        sys.exit(1)
    sp, reset = struct.unpack_from('<II', data, 0)
    print('%s: OK  %d bytes (%.1f%% of slot), SP=0x%08X reset=0x%08X'
          % (path, len(data), 100.0 * len(data) / (APP_LIMIT - APP_BASE), sp, reset))


if __name__ == '__main__':
    main()
