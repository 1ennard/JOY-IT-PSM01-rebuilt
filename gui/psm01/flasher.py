"""Firmware update for the JT-PSM01 through its USB mass-storage bootloader.

Update flow (identical to the Joy-IT tool + manual):

1. the running firmware receives ``F1 C0 00 01 01 02`` (BOOT), stores the
   update flag in its settings page and resets - or the user holds the
   HOME button while plugging in the micro-USB cable (Joy-IT ReadMe);
2. the bootloader enumerates as a USB drive;
3. the ``.bin`` application image is copied onto that drive;
4. the bootloader programs it and starts the application.

The bootloader itself (0x08000000-0x080077FF) is never modified, so the
stock firmware can always be restored the same way.
"""
from __future__ import annotations

import os
import shutil
import struct
import sys
import time
from dataclasses import dataclass, field
from typing import Callable, List, Optional, Set

APP_BASE = 0x08007800
APP_LIMIT = 0x0803F800
RAM_LO, RAM_HI = 0x20000000, 0x20008000
REBUILT_TAG = b'PSM01-rebuilt '


@dataclass
class ImageInfo:
    path: str
    size: int
    sp: int = 0
    reset: int = 0
    kind: str = 'unknown'          # 'rebuilt', 'stock', 'unknown'
    version: str = ''
    errors: List[str] = field(default_factory=list)

    @property
    def ok(self) -> bool:
        return not self.errors

    def summary(self) -> str:
        s = '%s firmware %s, %d bytes, SP=0x%08X, reset=0x%08X' % (
            self.kind, self.version or '?', self.size, self.sp, self.reset)
        if self.errors:
            s += '\n  ' + '\n  '.join('ERROR: ' + e for e in self.errors)
        return s


def inspect_image(path: str) -> ImageInfo:
    data = open(path, 'rb').read()
    info = ImageInfo(path=path, size=len(data))
    if data[:4] == b':020' or data[:1] == b':':
        info.errors.append('this is an Intel-HEX file, the bootloader needs the raw .bin')
        return info
    if len(data) < 0x200:
        info.errors.append('file too small for a firmware image')
        return info
    if APP_BASE + len(data) > APP_LIMIT:
        info.errors.append('image is %d bytes, the application slot holds %d'
                           % (len(data), APP_LIMIT - APP_BASE))
    info.sp, info.reset = struct.unpack_from('<II', data, 0)
    if not (RAM_LO < info.sp <= RAM_HI) or info.sp & 3:
        info.errors.append('initial stack pointer 0x%08X is not in SRAM - not a Cortex-M image' % info.sp)
    if not info.reset & 1:
        info.errors.append('reset vector is not a Thumb address')
    if not (APP_BASE <= (info.reset & ~1) < APP_BASE + len(data)):
        base_guess = 0x08000000 if (info.reset & ~1) < APP_BASE else None
        msg = 'reset vector 0x%08X lies outside the image when loaded at 0x%08X' % (info.reset, APP_BASE)
        if base_guess is not None:
            msg += ' (image linked for 0x08000000? that would overwrite the bootloader)'
        info.errors.append(msg)
    i = data.find(REBUILT_TAG)
    if i >= 0:
        info.kind = 'rebuilt'
        info.version = data[i + len(REBUILT_TAG):i + len(REBUILT_TAG) + 16].split(b'\0')[0].decode('latin-1')
    elif b'Model:JT-PSM01' in data:
        info.kind = 'stock'
        j = data.find(b'Version:')
        if j >= 0:
            info.version = data[j + 8:j + 20].split(b'\0')[0].decode('latin-1')
    return info


# ---------------------------------------------------------------- volumes
def list_volumes() -> Set[str]:
    """Mount points / drive roots that could be the bootloader drive."""
    vols: Set[str] = set()
    if sys.platform.startswith('win'):
        import ctypes
        import string
        mask = ctypes.windll.kernel32.GetLogicalDrives()
        for i, letter in enumerate(string.ascii_uppercase):
            if mask & (1 << i):
                root = '%s:\\' % letter
                if ctypes.windll.kernel32.GetDriveTypeW(ctypes.c_wchar_p(root)) == 2:   # removable
                    vols.add(root)
    elif sys.platform == 'darwin':
        if os.path.isdir('/Volumes'):
            vols.update(os.path.join('/Volumes', d) for d in os.listdir('/Volumes'))
    else:
        try:
            with open('/proc/mounts') as f:
                for line in f:
                    parts = line.split()
                    if len(parts) >= 3 and parts[2] in ('vfat', 'msdos', 'fat', 'exfat'):
                        vols.add(parts[1].replace('\\040', ' '))
        except OSError:
            pass
        for root in ('/media', '/run/media'):
            if os.path.isdir(root):
                for u in os.listdir(root):
                    p = os.path.join(root, u)
                    if os.path.isdir(p):
                        vols.update(os.path.join(p, d) for d in os.listdir(p))
    return vols


def wait_new_volume(before: Set[str], timeout: float = 60.0, poll: float = 0.5,
                    cancel: Optional[Callable[[], bool]] = None) -> Optional[str]:
    t0 = time.time()
    while time.time() - t0 < timeout:
        if cancel and cancel():
            return None
        new = sorted(list_volumes() - before)
        new = [v for v in new if os.path.isdir(v) and os.access(v, os.W_OK)]
        if new:
            return new[0]
        time.sleep(poll)
    return None


def copy_image(image: str, volume: str, name: Optional[str] = None) -> str:
    dst = os.path.join(volume, name or os.path.basename(image))
    with open(image, 'rb') as src, open(dst, 'wb') as out:
        shutil.copyfileobj(src, out)
        out.flush()
        os.fsync(out.fileno())
    if hasattr(os, 'sync'):
        os.sync()
    return dst


def wait_volume_gone(volume: str, timeout: float = 60.0, poll: float = 0.5) -> bool:
    t0 = time.time()
    while time.time() - t0 < timeout:
        if not os.path.isdir(volume) or volume not in list_volumes():
            return True
        time.sleep(poll)
    return False


# ---------------------------------------------------------------- workflow
class FlashError(Exception):
    pass


def flash(image: str, device=None, volume: Optional[str] = None,
          log: Callable[[str], None] = print, wait_drive: float = 60.0,
          cancel: Optional[Callable[[], bool]] = None) -> str:
    """Run the full update.  ``device`` is an open :class:`PSM01` (optional);
    without it the user must start the bootloader manually.  Returns the path
    written on the bootloader drive."""
    info = inspect_image(image)
    log(info.summary())
    if not info.ok:
        raise FlashError('refusing to flash an invalid image')

    if volume is None:
        before = list_volumes()
        if device is not None:
            log('asking the firmware to restart into the USB bootloader ...')
            device.enter_bootloader()
        else:
            log('start the bootloader by hand: hold the HOME button while plugging in the micro-USB cable ...')
        log('waiting for the bootloader drive (%.0f s) ...' % wait_drive)
        volume = wait_new_volume(before, wait_drive, cancel=cancel)
        if volume is None:
            raise FlashError('no bootloader drive appeared - select it manually')
    log('bootloader drive: %s' % volume)
    time.sleep(1.0)                       # let the OS finish mounting
    dst = copy_image(image, volume)
    log('copied %s -> %s' % (os.path.basename(image), dst))
    log('waiting for the device to program and restart ...')
    if wait_volume_gone(volume, 60.0):
        log('bootloader finished, device restarting')
    else:
        log('drive still present - if nothing happens, eject it and power-cycle the PSM01')
    return dst
