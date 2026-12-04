# Flashing the PSM01

The PSM01 keeps Joy-IT's USB mass-storage bootloader in the first 30 KiB of
flash.  Neither the GUI nor the rebuilt firmware ever writes to it, so every
update – including going back to the stock firmware – works the same way.

**Before you start:** disconnect any load, switch the output off and power
the PSM01 from a supply you trust (the update itself only needs USB).

**Once BOOT is sent, an image must be copied.** The bootloader does not clear
the update request: ejecting the drive or power-cycling brings you back into
the bootloader, not into the app. Have the stock `.bin` at hand before you
start.

**Host notes (tested 2026-12-04):**
- Linux, unit directly on a USB-A port: works.
- macOS 27 through a USB-C dock (GenesysLogic hub): the copy was **not
  accepted** (no restart, the file vanished after remount). Not yet isolated
  whether macOS (FSKit msdos, `.fseventsd`) or the dock is the cause. Use
  Linux or Windows until then.

## With the GUI (recommended)

1. Start `PSM01-Control` (or `python -m psm01`), connect to the device.
2. *Firmware* tab → *Browse…* → pick the `.bin`
   (`APP_JT-PSM01_REBUILT_V1.0.0.bin` or Joy-IT's `APP_JT-PSM01_V1.0.1_260709.bin`).
   The file is checked: raw binary, vector table valid, linked for
   0x08007800, fits below the settings sector.
3. *Flash firmware*.  The tool sends the BOOT command (`F1 C0 00 01 01 02`),
   the PSM01 restarts into the bootloader, a new USB drive appears (~2.5 s;
   label `JT-PSM01`, FAT12, 8 MB, contains only `Ready.TXT`; USB
   2E3C:5720 "AT32 Mass Storage"), the image is copied, the device programs
   it and restarts into the app by itself. `Ready.TXT` stays; no
   `Success.TXT` is shown.
4. Reconnect.  The status line shows `FW V1.0.0-RB (PSM01-rebuilt 1.0.0)`.

If the drive is not detected automatically (no auto-mount on Linux, …),
mount it and use *Flash to drive…*.

## Command line

```
python -m psm01 inspect APP_JT-PSM01_REBUILT_V1.0.0.bin
python -m psm01 flash   APP_JT-PSM01_REBUILT_V1.0.0.bin            # auto
python -m psm01 flash   APP_JT-PSM01_REBUILT_V1.0.0.bin --drive /media/$USER/XXXX
```

## By hand / recovery

1. Unplug the micro-USB cable.
2. Hold the **HOME** button (Joy-IT ReadMe wording) and plug the cable in.
3. A USB drive appears.  Copy the `.bin` onto it, wait until the drive
   disappears and the app starts.

Do not name an image `A` + 6 hex digits (e.g. `A000000.bin`): in Artery's
reference MSC-IAP bootloader, which this one is based on, such a name is read
as the target flash offset.

## Restoring the stock firmware

Download `JT-PSM01 Firmware V1.0.1` from the Joy-IT product page and flash
the contained `APP_JT-PSM01_V1.0.1_260709.bin` with any method above.  The
calibration record is shared, so nothing needs to be re-calibrated.
