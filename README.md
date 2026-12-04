# JOY-IT PSM01 rebuilt

Reverse engineering, open replacement firmware and a cross-platform
control & flashing GUI for the **Joy-IT JT-PSM01** compact USB-C / DC lab
power supply (0–30 V, 0–5 A, 150 W, AT32F415, 2.8" ST7789 display).

| | |
|-|-|
| ![device UI](docs/img/ui_main_on.png) | ![GUI](docs/img/gui_control.png) |
| on-device UI of the rebuilt firmware (host-rendered) | *PSM01 Control & Flash* (demo mode) |

> **Status / safety.**  Everything here was derived from the vendor files
> without access to a physical PSM01.  The firmware reproduces the stock
> firmware's hardware set-up register-for-register (checked in an emulator on
> every build) and its control routines bit-for-bit where tested, but it has
> **not been run on real hardware yet**.  First tests: no load, low set-points,
> current limit low, watch the output with a meter.  The stock bootloader is
> never touched, so the original firmware can always be restored
> ([docs/flashing.md](docs/flashing.md)).  Use at your own risk.

## What is in here

```
CLAUDE.md             handover notes for an agent working with a real device on USB
docs/                 reverse-engineering report, hardware map, protocol, flashing guide
firmware/             PSM01-rebuilt firmware (C, arm-none-eabi-gcc, Artery AT32 library)
  src/app/            portable logic: PSU control, protocol, settings, UI, input
  src/hal_at32.c      AT32F415 board layer (clocks, GPIO, PWM, ADC/DMA, LCD, USB CDC, flash)
  test/               host unit tests, UI preview renderer, emulator smoke test
gui/                  Python package psm01: protocol, device client, flasher, simulator, CLI, Tk GUI
tools/re/             reproducible RE toolkit (artifact fetcher, Unicorn board emulator, ...)
```

## Findings in one page

* MCU **Artery AT32F415xC**, 144 MHz from the internal RC.  Flash: Joy-IT USB
  mass-storage bootloader at 0x08000000 (30 KiB), application at **0x08007800**,
  settings + factory calibration at **0x0803FC00**.
* The power stage is analogue: **TMR9 CH1/CH2 (PB14/PB15)** are PWM-DACs for
  the voltage/current references (3-segment calibration), PB11 enables the
  converter, PB12 switches the output, PB1 tells CC from CV.  Buck topology:
  Vset is limited to Vin − 0.2 V.
* PC link: USB CDC (VID 2E3C / PID 5740), frames `F1 cmd item len data chk`.
  Beyond the PDF: bulk read `FF`, strings `DE/DF/E0`, address handshake `E1`
  and **`C0` = enter firmware update** (sets a flag in the settings page and
  resets into the bootloader, which then appears as a USB drive).
* Details: [docs/reverse-engineering.md](docs/reverse-engineering.md),
  [docs/hardware.md](docs/hardware.md), [docs/protocol.md](docs/protocol.md).

## Firmware (PSM01-rebuilt)

Drop-in application image for the stock bootloader:

* same pin/timer/ADC/LCD configuration as the original, same power-up/down
  and discharge sequencing, same set-point and measurement scaling;
* reads and writes the **original settings record**, so each unit keeps its
  factory calibration and you can switch back and forth with the stock
  firmware;
* protections OVP / OCP / OPP / OTP / LVP / REP evaluated at 500 Hz in the
  ADC interrupt, fault handlers switch the power path off;
* honest readouts (no snapping of Vout/Iout to the set values), energy meter,
  6 presets, key lock, English/German UI;
* 100 % compatible with the Joy-IT Windows software, plus read-only items
  `E9` (firmware id) and `EA` (calibration).

Keys: **SET** edit V → I → done · **◀ ▶** digit · dial value · **GROUP**
next preset (hold: preset menu) · **MENU** settings · **POWER** output (hold: key lock).

```
sudo apt install gcc-arm-none-eabi libnewlib-arm-none-eabi
make -C firmware            # -> firmware/build/APP_JT-PSM01_REBUILT_V1.0.0.bin
sh tools/re/fetch_artifacts.sh   # stock image for the golden tests (git-ignored)
pip install unicorn pillow  # emulator, also generates the golden data
make -C firmware test       # 128 host tests (golden data generated from the stock firmware)
make -C firmware emu        # boot the ARM image in the emulator, compare with stock set-up
make -C firmware preview    # render the UI screens to docs/img
```

Image: 78 KiB of the 224 KiB slot, 14 KiB of 32 KiB RAM.

## GUI / CLI (PSM01 Control & Flash)

Python ≥ 3.8 with Tkinter and pyserial – Windows, macOS, Linux.  Works with
stock and rebuilt firmware.

```
pip install ./gui            # or: pip install pyserial && cd gui && python -m psm01
psm01-gui                    # GUI
psm01 status                 # CLI: ports | status | set | monitor | inspect | flash | boot
```

* live V / I / P, input, temperature, CC/CV, protection state, Ah / Wh
* live plot and CSV recording
* set-points, presets, protection limits, brightness, volume, metering
* automation: voltage / current sweeps and step sequences
* **firmware flashing**: validates the image, sends BOOT, waits for the
  bootloader drive, copies the image, waits for the restart; manual drive
  selection for recovery
* *Demo (simulated PSM01)* port for trying everything without hardware

Single-file executables for all three systems are built by the GitHub
Actions workflow (`.github/workflows/build.yml`, PyInstaller).

## Flashing in short

GUI → *Firmware* → *Browse…* → `APP_JT-PSM01_REBUILT_V1.0.0.bin` → *Flash
firmware*.  Recovery: hold **HOME** while plugging in the micro-USB cable,
copy the `.bin` onto the drive that appears.  See [docs/flashing.md](docs/flashing.md).

## License

Own code: MIT ([LICENSE](LICENSE)).  Third-party parts:
[docs/THIRD_PARTY.md](docs/THIRD_PARTY.md).  No Joy-IT binaries or documents
are included; `tools/re/fetch_artifacts.sh` downloads them for analysis.
Not affiliated with Joy-IT / SIMAC Electronics.
