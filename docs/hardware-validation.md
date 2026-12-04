# Hardware validation log

## 2026-12-04 – Step 0 baseline, stock firmware (read-only)

Host: macOS (Darwin 27.2), Python 3.13 venv with pyserial 3.5.
Port: `/dev/cu.usbmodem<serial>` (macOS). Unit serial not recorded.
Input supply: **none on USB-C/DC**, unit powered from micro-USB only
(Vin reads 3.87 V, status LVP).

| check | result |
|-------|--------|
| VID/PID | 0x2E3C / 0x5740, "AT32 Virtual Com Port" – pass |
| `ports` marks the unit | pass |
| reply before session (A1 DE while offline) | no bytes – matches doc |
| E1 address handshake | `01` – pass |
| DE / DF / E0 | `JT-PSM01` / `V1.0` / `V1.0` – pass |
| E9 / EA on stock | no reply (as expected) – pass |
| FF bulk read | 139 bytes, `AllData` parses, all values plausible – pass |
| checksums of 55 device frames | 0 bad |
| `status` CLI, Python API `refresh_all()` | pass |

Live values: Vset 16.00 V (stored as 15.9978), Iset 0.5 A, OVP 30 V, OCP 5.1 A,
OPP 150 W, OTP 80 °C, LVP 5 V, max_v (E2) = Vin − 0.2 = 3.67 V, max_i 5.1 A,
max_otp 99, brightness 10, volume 4, metering on, presets M1–M6 all 5 V / 1 A,
temperature 26.3 °C.

### Report timing, stock, output OFF (6 s capture)

| item | interval |
|------|----------|
| C0 Vin, C3 V/I/P, C4 temp, E2, E3 | all together, mean 607 ms (584–658 ms) |
| D9 Ah / DA Wh | not sent (metering on, output off) |
| DB / DC / DD | not sent unsolicited at session start |

**Differs from `docs/protocol.md`** (C3 every 100 ms, the others every 1 s).
The 100 ms figure may only hold with the output on; this still has to be
checked with an input supply. The rebuilt firmware uses fixed 100 ms / 1000 ms
periods regardless of the output state. Clients don't depend on the exact
period, so this is not a blocker.

## 2026-12-04 – Rebuilt image pre-flash gates (no device needed)

Toolchain: Arm GNU 15.3.Rel2 (GCC 15.3.1).

| gate | result |
|------|--------|
| `make -C firmware` | OK, 75,984 bytes (33.1 % of slot), SP 0x20008000, reset 0x0800E1CD. New ld warning: "LOAD segment with RWX permissions" (cosmetic, from newer binutils) |
| `make -C firmware test` | 128 passed, 0 failed |
| `make -C firmware emu` | passed, 57 registers compared, 199,241 LCD pixels |
| `pytest gui/tests` | 7 passed |
| `psm01 inspect` | rebuilt firmware 1.0.0, in slot |

## 2026-12-04 – BOOT path (user consent), stock firmware, macOS host

- `python -m psm01 boot` → drive appears after **2.5 s**.
- USB: VID 0x2E3C / **PID 0x5720** "AT32 Mass Storage", bcdDevice 0x0200,
  same USB serial as the CDC device. Media name "Msc iap".
- Volume label `JT-PSM01`, **FAT12**, 8,386,560 bytes (16380 × 512),
  device block 2048 B, cluster 8 KiB. Content: one empty `Ready.TXT`
  (dated 2008-04-18). This matches Artery's `virtual_msc_iap` example
  (AT32F415 firmware library); there, success renames the file to
  `Success.TXT` (`Failed`/`Large` on errors) and re-enumerates USB.
- macOS immediately writes a `.fseventsd/` directory onto the drive.
- **Eject alone does not return to the app**: the device stays in the
  bootloader (macOS remounts the drive).
- **Power-cycle (micro-USB unplugged ~5 s, no key held) also comes back in the
  bootloader**: the boot_request flag is not cleared by the bootloader, only by
  a running app. After `boot` you **must** copy an image.
- Copied stock `APP_JT-PSM01_V1.0.1_260709.bin` (sha256 verified) with `cp`
  + `sync`: the drive did not disappear and showed no status change within
  40 s. After unmount/remount the `.bin` was gone and only `Ready.TXT` was
  listed (no `Success.TXT`). After a power-cycle it came up in the bootloader
  again → **the upgrade did not complete when copied from macOS (FSKit msdos
  driver, Darwin 27.2)**.
  Suspected cause, based on the Artery reference: every root-directory write
  resets the byte counter (`file_write_nr = 0` in
  `flash_fat16_boot_dir_write`), and the first data block of the session (here
  macOS's `.fseventsd`) latches the SP/PC check. Not confirmed for the Joy-IT
  variant.
- Artery reference note: a file name `A` + 6 hex digits is taken as the
  target **flash offset**. Our image names (`APP_…`) fall back to the default
  address; the flasher must never produce such a name.

## 2026-12-04 – Stock restore from Linux

- The user copied the same stock `.bin` onto the bootloader drive from a
  **Linux** host by hand: the upgrade completed and the app came back after
  re-plugging.
- `status` afterwards is identical to the step 0 baseline (Vset/Iset,
  OVP/OCP/OPP/OTP/LVP, presets M1–M6, metering), so **the bootloader does
  not touch the settings sector** (0x0803F800) and calibration survives an
  update.
- Drive behaviour on Linux: `Ready.TXT` **stayed**, and the unit restarted
  into the app **by itself** (no re-plug needed). So Joy-IT's bootloader
  differs from the Artery reference (no `Success.TXT`).
- Conclusion: the bootloader path works. The failure on the Mac is host-side:
  either macOS 27 (FSKit msdos) or the USB-C dock (GenesysLogic USB 2.1/3.1
  hub) the unit was attached through on the Mac. On Linux it was plugged
  directly into a USB-A port. Not yet isolated. Until then, flash from
  Linux/Windows.

## 2026-12-04 – Step 0 no-load test, stock V1.0.1 (user consent)

Input: user's supply on USB-C/DC, Vin 12.19 V (E2 max_v = 11.99 V). Output
terminals open. Limits OVP 6 V, OCP 0.2 A, Iset 0.1 A. **No DMM available**:
only the device readout was logged, and stock snaps it to Vset.

| Vset | device Vout (settled) | first C3 after change | DMM |
|------|-----------------------|-----------------------|-----|
| 1.0 V (switch-on) | 1.000 | 0.439 | – |
| 3.3 V | 3.300 | 2.697 | – |
| 5.0 V | 5.000 | 4.642 | – |
| 5 → 1 V step down | 1.000 | 1.564 | – |
| switch-off | 0.000 | 0.447 | – |

- Iout 0.0000 A, Pout 0, mode CV (DD = 1), protection stays 0 throughout.
- Every step settles within one report period (< ~600 ms). Discharge 5 → 1 V
  shows no overshoot in the reports.
- **Report cadence with the output ON is also ~600 ms** (C3 mean 607–613 ms,
  min 589, max 628) for C0/C3/C4/E2/E3 together. `docs/protocol.md` (C3 every
  100 ms) is wrong for stock V1.0.1; the rebuilt firmware's 100 ms / 1 s is
  faster than stock (harmless for clients, but not parity).
- D9/DA (Ah/Wh) are not reported unsolicited even with the output on
  (metering on, 0 A).
- Stock sends **DD twice** per change (two identical frames, ~0–20 ms apart);
  DB once. No DC frames (no trip).
- 123 frames, 0 checksum errors.

## Still open (needs consent and/or an input supply)

- Flash rebuilt, first boot (output must stay off), EA calibration backup.
- DMM readings for the no-load table (accuracy cannot be judged without it).
- Load and protection tests (need a load and consent).

## Handover – unit state at end of the 2026-12-04 macOS session

- Firmware: **stock V1.0.1** (re-flashed from Linux), settings intact.
- Settings left at **safe test values**: Vset 1 V, Iset 0.1 A, OVP 6 V,
  OCP 0.2 A (before: Vset 16 V, Iset 0.5 A, OVP 30 V, OCP 5.1 A). OPP 150 W,
  OTP 80 °C, LVP 5 V unchanged.
- Rebuilt firmware **not flashed yet** (user's decision).
- On Linux: `tools/re/fetch_artifacts.sh` fetches the stock image again
  (gitignored). On macOS its `sha256sum -c` step fails; check with
  `shasum -a 256 -c` instead.
