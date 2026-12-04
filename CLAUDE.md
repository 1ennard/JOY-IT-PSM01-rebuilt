# CLAUDE.md – handover for an agent with a real JT-PSM01 on USB

This repository reverse-engineers the **Joy-IT JT-PSM01** USB-C / DC lab power
supply (0–30 V, 0–5 A, 150 W, rebrand of the FNIRSI DPS-150 family). It
contains an open replacement firmware (`firmware/`), a Python control-and-flash
GUI/CLI (`gui/`) and the RE toolkit (`tools/re/`).

**Everything so far was done without hardware.** The firmware was checked only
in host unit tests and in a Unicorn board emulator. Your job, as an agent with
the device attached, is to validate the firmware and GUI on the real unit, fix
what reality disagrees with, and close the open points listed below.

Read first: `README.md`, `docs/hardware.md`, `docs/protocol.md`,
`docs/flashing.md`, `docs/reverse-engineering.md`.

---

## 1. Safety rules (read before touching the device)

This is a power supply. A firmware bug can put up to ~30 V / 5 A on whatever is
connected, or cook the converter.

1. **Ask the user before**:
   - flashing any image;
   - switching the output on with a load connected;
   - running any protection-trip test;
   - doing anything over SWD.
   State what you will do and what can go wrong. Reading status, `ports`,
   `status`, `monitor` and image `inspect` need no confirmation.
2. **First power-ups of a new build**: no load, Vset ≤ 5 V, Iset ≤ 0.1 A,
   OVP/OCP set low (e.g. OVP 6 V, OCP 0.2 A). Ask the user to watch the
   output with a multimeter and report the reading; never assume the device
   readout is right.
3. **Input supply**: use a current-limited bench supply or a known-good USB-PD
   charger. LVP must stay meaningful. Remember the stage is a **buck**, so
   Vout ≤ Vin − 0.2 V.
4. **Never write the bootloader** (0x08000000–0x080077FF). It is the only
   recovery path, and no copy of it exists. The linker script and
   `gui/psm01/flasher.py` keep images in 0x08007800–0x0803F7FF; keep it so.
5. **SWD caution** (only if the user has a probe):
   - Do **not** mass-erase.
   - Do **not** change or disable the AT32 flash access protection (FAP):
     clearing FAP triggers a mass erase and destroys the bootloader and the
     factory calibration.
   - Reading is fine if FAP is off. If FAP is on, stop and tell the user.
6. **Calibration is per unit** and lives only in the settings record at
   0x0803FC00. Back it up (section 5, step 2) before experimenting with
   settings code. Never flash a build that changes `settings.c` encoding
   without the golden test passing.
7. If the device behaves unexpectedly (output on at boot, wrong voltage,
   no display): tell the user to unplug the input power immediately, then
   recover via `docs/flashing.md` (hold HOME while plugging in micro-USB,
   copy the stock `.bin`).

---

## 2. Repository map

```
CLAUDE.md                 this file
README.md                 overview, status, quick start
docs/
  reverse-engineering.md  how the analysis was done, settings record, update path, intentional differences
  hardware.md             MCU, flash map, full pin map, final register values, power-stage sequences, calibration math
  protocol.md             USB CDC protocol incl. undocumented items (FF, DE/DF/E0, E1, C0 BOOT, B0)
  flashing.md             GUI/CLI/manual flashing and stock restore
  THIRD_PARTY.md          licenses (Artery BSD-3, CMSIS Apache-2.0, DejaVu)
  img/                    UI previews (host-rendered), GUI screenshots
firmware/
  Makefile                all | test | emu | preview | fonts | clean
  ld/psm01_app.ld         FLASH 0x08007800 len 0x38000, assert below settings sector
  src/main.c              init -> app_init -> start -> loop(hal_board_poll, app_loop)
  src/board.h             addresses, pin bits, stock register values, timer periods
  src/hal_at32.c          AT32F415 board layer: clocks, GPIO, TMR, ADC+DMA, EXINT encoder, SPI LCD, USB CDC, flash, faults
  src/at32f415_conf.h, usb_conf.h   (USB_VBUS_IGNORE)
  src/app/                portable logic (also compiled on the host)
    hal.h                 HAL interface between app and board
    settings.{h,c}        stock-compatible 200-halfword record codec + bit-exact defaults
    psu.{h,c}             measurement, calibration, set-point -> PWM, on/off/discharge sequencing, protections, metering
    protocol.{h,c}        frame parser, read/write handlers, periodic reports, E9/EA extensions
    app.{h,c}             glue: settings load/save scheduling, bootloader request, main loop
    ui.c gfx.{h,c} fonts.c input.{h,c}   on-device UI (MAIN / MENU / UPDATE), 4-bit fonts, keys + encoder
  test/                   host tests (test_main.c, host_hal.*), preview.c, emu_smoke.py, fixtures/ (generated, git-ignored)
  tools/                  gen_fonts.py, check_image.py
  vendor/artery/          Artery AT32F415 library V2.1.8 (system_at32f415.c patched: VECT_TAB_OFFSET overridable)
gui/
  psm01/protocol.py       frames, Item enum, AllData (FF), Calibration (EA)
  psm01/device.py         PSM01 client (threaded reader, handshake, setters, enter_bootloader)
  psm01/flasher.py        inspect_image, volume detection, copy, full flash flow
  psm01/simulator.py      SimulatedPSM01 (demo port, used by tests)
  psm01/gui.py            Tk GUI (Control / Automation / Firmware tabs)
  psm01/cli.py            ports | status | set | monitor | inspect | flash | boot
  tests/test_psm01.py     pytest
tools/re/                 fetch_artifacts.sh, psm01_emu.py, rwdata.py, callfn.py, make_fixtures.py, decompile.py, names.txt
.github/workflows/build.yml   firmware build+test+emu, gui tests, PyInstaller apps (Win/macOS/Linux)
```

`tools/re/work/` (the downloaded Joy-IT files) is git-ignored. **Never commit
Joy-IT binaries, the PC tool, the PDFs or a bootloader dump.**

---

## 3. Build and test

```sh
# toolchain (Debian/Ubuntu)
sudo apt install gcc-arm-none-eabi libnewlib-arm-none-eabi python3-serial python3-tk
pip install unicorn pillow pytest          # emulator + preview + tests

sh tools/re/fetch_artifacts.sh   # Joy-IT files into tools/re/work/ (git-ignored)
make -C firmware -j4        # -> firmware/build/APP_JT-PSM01_REBUILT_V1.0.0.bin (+ .elf/.hex/.map)
make -C firmware fixtures   # golden data from the stock image -> firmware/test/fixtures/ (git-ignored)
make -C firmware test       # 128 host tests (ASan/UBSan); builds the fixtures if missing
make -C firmware emu        # boots the ARM image in Unicorn, compares 57 registers + ST7789 init with stock
make -C firmware preview    # renders UI screens to docs/img/*.png
python -m pytest -q gui/tests

cd gui && python -m psm01 --help           # CLI
cd gui && python -m psm01.gui              # GUI (or: pip install ./gui; psm01-gui)
```

Last known good: clean build with no warnings, 78,280 bytes (34 % of the
224 KiB slot), 14 KiB RAM; 128/128 host tests, emu smoke passed, 7/7 pytest.

**No Joy-IT-derived bytes in git.** The golden fixtures are generated from
the downloaded image and are git-ignored; history was rewritten on
2026-12-04 to remove the copies committed earlier. Keep it that way.

**All four must pass before you flash a build.** `firmware/tools/check_image.py`
runs automatically after `make` and rejects images outside the app slot.

Python note: some distro Python builds lack Tkinter (seen with 3.13). Use a
Python that has `tkinter` (e.g. `/usr/bin/python3` with `python3-tk`).

---

## 4. Talking to the device

### Host setup

- USB CDC ACM, **VID 2E3C / PID 5740** ("AT32 Virtual Com Port"). The data
  link is the micro-USB port; USB-C/DC is power input.
- Linux port is usually `/dev/ttyACM0`. The user needs to be in group
  `dialout`, or use a udev rule.
- **ModemManager** may probe the ACM port and send AT commands. Stop it, or
  add a udev rule:
  `ATTRS{idVendor}=="2e3c", ATTRS{idProduct}=="5740", ENV{ID_MM_DEVICE_IGNORE}="1", MODE="0666"`.
- Windows: COMx, no driver needed on Win10+. macOS: `/dev/cu.usbmodem*`.

### CLI (works with stock and rebuilt firmware)

```sh
cd gui
python -m psm01 ports                       # lists ports, marks the PSM01
python -m psm01 status  [-p PORT]           # full state dump (uses FF bulk read)
python -m psm01 set --volt 5 --amp 0.1 [--on|--off]
python -m psm01 monitor --csv log.csv --interval 0.2
python -m psm01 inspect IMAGE.bin           # validate an image (no device needed)
python -m psm01 flash IMAGE.bin [--drive /media/$USER/XXXX]   # ASK THE USER FIRST
python -m psm01 boot                        # only enter the bootloader      # ASK FIRST
```

### Python API (for scripted tests)

```python
import sys; sys.path.insert(0, 'gui')
from psm01.device import PSM01, find_ports
from psm01.protocol import Item, Calibration
with PSM01('/dev/ttyACM0') as d:          # session on + E1 address handshake + FF refresh
    print(d.identify())                   # {'model','hw','fw','rebuilt'}
    d.set_ovp(6.0); d.set_ocp(0.2)
    d.set_voltage(5.0); d.set_current(0.1)
    d.set_output(True)
    print(d.measurements())               # (Vout, Iout, Pout) from the C3 reports
    s = d.refresh_all()                   # AllData: vin, vset, iset, vout, iout, temp, presets, limits, ...
    d.set_output(False)
```

`d.read(item)` / `d.write(item, value)` work for any item. `d.get(item)` returns
the last cached value (reports update it). Closing sends session-offline, and
the firmware then saves settings.

### Protocol essentials (full table in `docs/protocol.md`)

- **Frame format:** `F1 cmd item len data chk` (host) / `F0 …` (device).
  `chk = (item + len + Σdata) & 0xFF`.
- **Byte order:** floats are little-endian. The Joy-IT PDF prints them MSB
  first.
- **Commands:** `C1` session (01 on / 00 off). Nothing else is answered until
  the session is open. `A1` read, `B1` write, `C0 00 01 01` BOOT. `B0` baud
  is ignored.
- **Reports:**
  - C3 (Vout, Iout, Pout) every 100 ms;
  - Vin, temperature, E2, E3, Ah, Wh every 1 s;
  - DB (output), DC (protection), DD (CC/CV) on change.
- **Rebuilt-only items:**
  - `E9` firmware id `"PSM01-rebuilt 1.0.0"`;
  - `EA` 24 floats = (k, b) × 3 segments for Vout-meas, Vset-PWM, Iout-meas,
    Iset-PWM.
  - `E0` reads `V1.0.0-RB` on rebuilt, `V1.0` on stock.
- **Protection codes (DC):** 0 OK, 1 OVP, 2 OCP, 3 OPP, 4 OTP, 5 LVP, 6 REP.

---

## 5. Hardware bring-up plan (suggested order)

Record every result in `docs/hardware-validation.md` (create it): date, unit
serial or label if any, input supply, DMM readings, pass/fail.

**Step 0 – baseline on the stock firmware (no flashing yet)**
- `python -m psm01 ports` and `status`. Confirm VID/PID, the `E1` handshake,
  `E0 = V1.0`, and that the FF layout parses (`AllData`).
- With no load, for Vset in {1, 3.3, 5, 12, 20, Vin−1} V at Iset 0.1 A, record:
  device Vout, user's DMM reading, and Vin.
  Note: stock snaps the displayed Vout to Vset within ±50 mV, so the DMM is
  the reference.
- Check what the protocol reports while the output is off, and the periodic
  report timing (C3 ≈ 100 ms).
- Verify the BOOT path **without flashing**: `python -m psm01 boot`, then
  record:
  - drive label, size and file system;
  - files present on the drive;
  - how long until it appears;
  - what happens if you just eject or power-cycle it. Expected: it returns to
    the app because nothing was copied, but **verify this**.
  This answers open points about the bootloader UX.

**Step 1 – flash the rebuilt firmware** (user consent)
- `make -C firmware && make -C firmware test && make -C firmware emu`.
- `python -m psm01 flash firmware/build/APP_JT-PSM01_REBUILT_V1.0.0.bin`.
- If auto-detection fails on Linux, mount the drive (`udisksctl mount -b /dev/sdX`)
  and use `--drive`.
- Note whether the bootloader cares about the file name (the flasher copies
  with the original name) and whether the drive disappears by itself.

**Step 2 – first boot and calibration backup**
- Expected screen: the MAIN screen with output OFF (compare
  `docs/img/ui_main_off.png`). **The output must not switch on at boot.** Ask
  the user to confirm with a DMM.
- `status` should show `FW V1.0.0-RB [PSM01-rebuilt 1.0.0]`.
- Immediately read `EA` and save it, e.g. to
  `docs/hardware-validation/calibration-<unit>.json` (ask the user whether
  per-unit data may be committed):
  `cal = d.read(Item.CALIBRATION)` (item `EA`) returns a
  `protocol.Calibration` with `vout_meas`, `vset_pwm`, `iout_meas` and
  `iset_pwm`, each 3 × (k, b). Store it with `dataclasses.asdict(cal)`.
- Compare it with the stock defaults in `docs/hardware.md`. A real unit should
  differ slightly (factory calibrated). If it equals the defaults exactly, the
  record may not have had the magic (`settings_valid` false) – investigate
  before going on.

**Step 3 – no-load voltage tests**
- Repeat the step 0 table with the rebuilt firmware. Device Vout and DMM must
  agree within ~1 % + 20 mV, and match the stock DMM readings for the same
  set-points (same PWM math, bit-exact tested).
- Check the discharge sequence on a large step down (e.g. 20 V → 5 V): it
  should be quick, with no overshoot.

**Step 4 – load tests** (user consent, power resistor or electronic load)
- **CC/CV detection:** with Iset below the load current the UI and DD must say
  CC; above it, CV. PB1 > 2.8 V means CV.
- **Current readout vs. DMM:** check 0.1, 0.5, 1, 2, 3, 5 A. Iout segment
  boundary is a pin voltage of 0.5958 V.
- **Protections, one at a time, with low limits:**
  - OVP: set the limit below Vset;
  - OCP: set the limit below the load current;
  - OPP;
  - OTP: lower it to ambient + a few °C and warm the unit gently;
  - LVP: raise it above Vin;
  - REP (code 6).
  Each must switch off, beep and report DC. Trips are blanked for 800 ms after
  switch-on, need 3 consecutive 2 ms blocks, and REP needs 25 blocks.
- **Metering:** Ah/Wh against expected values.

**Step 5 – UI and inputs**
- All six keys and the encoder (direction!), key repeat and long-press.
- Menu, language EN/DE, brightness 1–14, volume 0–14, presets 1–6, key lock
  (hold POWER).
- Firmware update entry from the menu (hold SET) and from the protocol.
- Find out **which key is "HOME"** for the manual bootloader entry. Likely K1
  MENU (PB3). Have the user try each key while plugging in micro-USB, then
  document it in `docs/flashing.md` and the README.

**Step 6 – compatibility**
- If a Windows machine is available, check the Joy-IT PC tool against the
  rebuilt firmware: connect, set values, presets, BOOT button.
- Switch back to stock (flash `APP_JT-PSM01_V1.0.1_260709.bin`). Confirm the
  calibration and presets survived, then flash rebuilt again.

**Step 7 – GUI on real hardware**
- GUI Control / Automation / Firmware tabs end to end; CSV recording; plot.
- Fix anything that only shows up with real timing: USB CDC throughput,
  report bursts, reconnect after the bootloader.

---

## 6. Key facts you will need (details in `docs/hardware.md`)

### MCU and memory
- Artery **AT32F415xC** (Cortex-M4, no FPU, 256 KiB flash, 32 KiB SRAM),
  144 MHz from HICK/2 × 36. APB1/APB2 run at 72 MHz, USB at 48 MHz.
- Flash:
  - bootloader 0x08000000–0x080077FF;
  - app 0x08007800 (vector table offset 0x7800);
  - settings sector 0x0803F800 (2 KiB), record at 0x0803FC00.

### Settings record (200 halfwords)
- hw0 = `0x66<<8 | boot_request`.
- hw1–106 = 53 floats (low halfword first). Order is in
  `settings.c`/`docs/reverse-engineering.md`.
- hw107 = `lang<<8 | theme`.
- hw108 = `metering<<8 | bright<<4 | vol`.
- hw109 = `factory_mode<<14 | group<<10`.
- hw110–199 are kept.
- Without the magic, defaults are used and written. The rebuilt firmware
  clears boot_request on start and writes only on change, delayed 200–2000 ms.

### Power stage
- **Set-point DACs:**
  - PB14 = TMR9 CH1 → Vset, PB15 = TMR9 CH2 → Iset (PWM-DACs, PR 20000).
  - `counts = trunc(x·k + b)`, segment 0 if x ≤ 5 V / 2 A, segment 1 if
    ≤ 15 V / 3 A, else segment 2.
- **Control pins:**
  - PB11 converter enable.
  - PB12 output switch.
  - PA1 TMR2 CH2 drive: 180 on, 0 off.
  - PB8 TMR10 CH1 bias: 2491 on, 1800 off.
- **On sequence:** PB11=1, drive 180, wait 1 ms, set DACs, bias 2491, PB12=1,
  800 ms blanking.
- **Off sequence:** Vset 0, Iset counts(0 A) ≈ 1075, drive 0, PB11=0,
  bias 1800, PB12=0.

### ADC
- TMR1 triggers at 5 kHz; DMA1 CH1 fills a 50-sample circular buffer
  (500 Hz blocks).
- Channels:
  - PA0 Vin = Vpin × 14.3;
  - PA2 Vout (calibrated);
  - PA3 Iout (calibrated);
  - PA4 NTC (β3950, 10 k, −272.65);
  - PB1 CC/CV.

### Keys, encoder and display
- Keys (active low): PB3 MENU, PB4 GROUP, PB5 ◀, PB13 ▶, PB7 SET, PC15 POWER.
- Encoder: PC13/PC14 via EXINT.
- PF6 low = USB VBUS present.
- Display: ST7789 320×240 RGB565 on SPI1 (PA5/PA7), DC PB10, CS PB2, RST PB0.
  Backlight PB6 = TMR4 CH1 (30 × level). Buzzer PB9 = TMR4 CH4 (5 × volume).

### Other ports
- USART1 (PA9/PA10, 9600 8N1): the stock factory calibration talks SCPI to an
  electronic load. Not implemented in the rebuilt firmware.
- SWD is enabled, JTAG is disabled (PB3, PB4 and PA15 are used as GPIO).

### Stock firmware function addresses (for further RE, V1.0.1 image, base 0x08007800)

| function | address |
|----------|---------|
| `set_vset_pwm` | 0x0801510C |
| `set_iset_pwm` | 0x0801505C |
| output on | 0x0801A720 |
| output off | 0x08018D14 |
| discharge | 0x0800ABF0 / 0x08010E14 |
| `cmd_C0_boot` | 0x0800C794 |
| `cmd_A1_read` | 0x0801673C |
| `cmd_B1_write` | 0x08016AA4 |
| Vin scale | 0x0800D2C4 |
| CC/CV | 0x08011170 |
| NTC | 0x08010FF0 |
| encoder | 0x0801ACD0 |

Keil soft-float helpers:

| helper | address |
|--------|---------|
| fmul | 0x0801E2FC |
| fadd | 0x0801DEFC |
| cfcmple | 0x0801E294 |
| f2uiz | 0x0801E1FC |
| dmul | 0x0801DA50 |
| ddiv | 0x0801D600 |
| d2f | 0x0801D424 |

More names are in `tools/re/names.txt`.

---

## 7. Open points (to resolve with hardware)

- [ ] Which key is "HOME" for manual bootloader entry.
- [ ] Bootloader drive behaviour (partly resolved 2026-12-04, see
  `docs/hardware-validation.md`):
  - [x] label `JT-PSM01`, FAT12 8 MB, only `Ready.TXT`, USB 2E3C:5720;
  - [x] auto-restarts into the app after a good copy (Linux); `Ready.TXT` stays;
  - [x] boot_request is **not** cleared by the bootloader: after BOOT, eject or
    power-cycle returns to the bootloader until an image is copied;
  - [x] settings/calibration survive a stock re-flash;
  - [ ] copy from macOS + USB-C dock failed: isolate whether macOS or the dock;
  - [ ] file-name rules (Artery reference: `A`+6 hex = offset), bad image.
- [ ] Function of PA15 (driven high), PF7 (driven low), the TMR2 ~400 kHz
  drive on PA1 and the TMR10 bias PWM on PB8. These are reproduced 1:1; probe
  them with a scope only if the user wants to.
- [ ] Real-world accuracy of the rebuilt readouts vs. stock and vs. DMM.
- [ ] Protection timing on real loads. REP thresholds may need tuning:
  `REP_BLOCKS`, back-feed rule Vout > Vset + 1 V for 150 blocks.
- [ ] USB CDC robustness: long monitor sessions, disconnect/reconnect,
  host-side buffer bursts.
- [ ] Encoder direction and debouncing (`input.c`), key long-press timing
  (`INPUT_LONG_MS` 800).
- [ ] LCD orientation, colours and byte order on the real panel (MADCTL `36 60`).
- [ ] Optional: dump the bootloader over SWD (read-only, FAP off) so it can be
  analysed. **Do not commit the dump.**

---

## 8. Known limitations and gotchas

- **No hardware watchdog** in the rebuilt firmware yet. HardFault, BusFault
  and UsageFault switch the power path off and reset (`hal_at32.c`), but a
  hang does not. Adding the IWDG is a good early task; keep a timeout well
  above the worst-case flash erase time.
- The ADC clock is 18 MHz in the rebuilt firmware (stock 36 MHz, above the
  data-sheet limit). Readings may differ marginally from stock because of
  that and because rebuilt does not snap values.
- The Joy-IT PC tool's `B0` frame has a stale checksum and is dropped. That is
  correct behaviour; do not "fix" the firmware to accept bad checksums.
- Stock behaviour: only `C1` is answered while offline, and the panel is
  locked except POWER while a session is open. Keep this compatible.
- USB CDC TX: `hal_at32.c` waits for `g_tx_completed` before refilling and
  sends a ZLP after 64·n-byte transfers. Regressions here show up as stalled
  reports on Windows.
- Settings writes erase a 2 KiB sector. Keep them rare (changed-only,
  delayed); never write in a loop.

### Emulator (Unicorn) quirk
- Use `mmio_map` for peripherals; plain memory hooks inside a Thumb IT block
  corrupt the IT state (seen as a skipped TBB).
- `tools/re/psm01_emu.py --ms-addr` needs the address of the firmware's ms
  counter (`s_ms` in the rebuilt ELF).

### RE environment
- REA (`rea-agents` 7.0.0) was used for vector-table decoding; its Ghidra
  provider failed because Ghidra downloads were blocked in the cloud
  container. A local machine can probably install Ghidra.
- ILSpy needs `DOTNET_ROLL_FORWARD=Major` with `ilspycmd` 8.2.
- The stock RW data is Keil-compressed; use `tools/re/rwdata.py`.

---

## 9. Working conventions

- **Stock parity first.** Hardware set-up and power sequencing must stay
  identical to stock unless hardware testing proves stock wrong. Then
  document the change in `docs/reverse-engineering.md` → "Differences"; if
  register values change, update the `IGNORE` handling in `emu_smoke.py`
  (the compared register list is `REF_REGS` in `tools/re/make_fixtures.py`).
- Every behaviour change in `firmware/src/app/` gets a host test in
  `firmware/test/test_main.c`. Every protocol change gets a pytest test and a
  `docs/protocol.md` update. Keep `gui/psm01/simulator.py` in sync so demo
  mode stays realistic.
- Bump `VERSION` in `firmware/Makefile` and `FW_VERSION`/`FW_ID` in
  `firmware/src/app/protocol.h` together for any image you hand to the user.
- Code style: C11, `-Wall -Wextra` clean, no dynamic allocation, no floats in
  ISRs beyond what `psu_adc_block` already does (soft-float, the budget is
  ~2 ms per block).
- Git: work on a feature branch; commit with clear messages; don't open PRs
  unless asked. Don't commit vendor binaries, dumps or per-unit data without
  the user's OK.
- When results from the real device contradict the docs, fix the docs in the
  same commit as the code.
