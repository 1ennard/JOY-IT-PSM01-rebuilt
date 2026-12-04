# Reverse engineering the Joy-IT JT-PSM01

Target: Joy-IT **JT-PSM01** compact USB-C / DC power supply (0–30 V, 0–5 A,
150 W, 2.8" display).  Its protocol and features match the FNIRSI DPS-150
family.

## Material (downloaded from joy-it.net, not redistributed here)

| file | SHA-256 |
|------|---------|
| `APP_JT-PSM01_V1.0.1_260709.zip` (firmware) | `ed0ebac5…eb51358` |
| `APP_JT-PSM01_V1.0.1_260709.bin` | `f67353ee…bbcc187` |
| `JT-PSM01-PC Software.zip` (Windows tool) | `957c9471…2b5cf6649b17e61d0435bc87a1b8` |
| `JT-PSM01_Communication-Protocol_2026-06-30.pdf` | `ac32c79d…a1259718` |
| `JT-PSM01_Manual_2026-09-18.pdf` | `f3959bc7…d7cba3` |

`tools/re/fetch_artifacts.sh` downloads and verifies them.  The bootloader
(first 30 KiB of flash) is not part of any download and was not analysed.

## Tooling

* **REA (Reverse Engineer Anything)** `rea-agents` 7.0.0 – vector table
  decoding with the AT32F415 SVD (`inspect-firmware-vector-table`), managed
  (.NET) inspection.  Its Ghidra provider could not be used: Ghidra
  downloads (GitHub, SourceForge) are blocked from the analysis machine.
* **ILSpy** (`ilspycmd`) – full C# decompilation of the PC tool (it ships
  with its PDB).
* **radare2** – function discovery, cross references, disassembly dump.
* **angr** decompiler – pseudo-C of selected firmware functions.
* **Unicorn** – the workhorse: `tools/re/psm01_emu.py` boots the image with
  modelled peripherals, logs every register write and renders the LCD SPI
  stream; `tools/re/callfn.py` executes single routines (used to identify the
  Keil soft-float library and to confirm behaviour at boundaries);
  `tools/re/make_fixtures.py` produces golden test data from the original
  code (generated locally, never committed).
* Artery's BSD-licensed AT32F415 firmware library (headers, SVD, USB stack).

## Step by step

1. **PC software.**  .NET 4.8 WinForms app (Chinese namespace
   `数控电源上位机`), Costura-packed.  `Command.cs`/`CmdMoudle.cs` give every
   frame the tool sends, `SerialData.cs` the 139-byte bulk layout.
   Findings beyond the PDF: items `DE/DF/E0` (strings), `E1` address
   handshake, `FF` bulk read, `B0` baud command (sent with a stale
   checksum – bug), and **`C0` = BOOT**, the button whose label reads
   *"Click BOOT, put the firmware into the U disk, restart the host
   software after the upgrade"*.
2. **Image layout.**  Cortex-M vector table at offset 0; the reset handler
   and Keil `__main` literals only line up with a load address of
   **0x08007800**.  `__scatterload` table → RW data compressed
   (Keil LZ77, decoded by `rwdata.py`) to 0x20000000 (0x690 bytes) + 0x49C0
   ZI.  The decompressed RW data contains the command dispatch table
   (`B0 A1 B1 C0 C1` → handlers), the key → action table (6 keys × 5
   screens) and the USB descriptors (VID 2E3C / PID 5740).
3. **MCU.**  IRQ layout (OTGFS1 = 67, 76 vectors), USB strings and flash
   size identify an **AT32F415xC**.
4. **Emulated cold boot.**  With peripheral stubs (PLL ready, SPI empty,
   OTG reset self-clearing, …) the firmware runs >20 M instructions:
   clocks, every GPIO mode, timers, ADC scan + DMA, EXINT, USB and the full
   ST7789 init sequence were captured – see [hardware.md](hardware.md).
5. **Semantics.**  Decompiling the set-point writers, ADC consumers,
   protection check, key callbacks, settings load/save and protocol handlers,
   with the soft-float helpers identified by execution
   (`0x0801E2FC` fmul, `0x0801DEFC` fadd, `0x0801E294` cfcmple,
   `0x0801E1FC` f2uiz, `0x0801DA50` dmul, `0x0801D600` ddiv, `0x0801D424` d2f,
   `0x0801A0F8` log, …).
6. **Verification by execution.**  Ambiguous comparisons were settled by
   running the original routine: CC/CV polarity of PB1, NTC formula (+0.5 K
   offset), breakpoint semantics (`<=`) of the calibration segments, the exact
   settings record.

## Settings / calibration record (0x0803FC00)

200 halfwords, written with a read-modify-erase-write of the 2 KiB sector
(`0x0801984` `flash_write_halfwords`), read back and compared.

| halfword | content |
|----------|---------|
| 0 | `0x66 << 8` magic \| **update request** (1 = bootloader must start USB update) |
| 1–106 | 53 floats (low halfword first): OVP, OCP, OPP, OTP, LVP, Vset, Iset, aux pair, Vin pair, aux Iset pair, aux Vset pair, Vout-meas ×3, Vset-PWM ×3, Iout-meas ×3, Iset-PWM ×3, two aux floats, presets 6 × (V, I) |
| 107 | language << 8 \| theme |
| 108 | metering << 8 \| brightness << 4 \| volume |
| 109 | factory-mode (2 bit) << 14 \| last group << 10 |
| 110–199 | unused (kept) |

Without the magic the stock firmware loads built-in defaults (a full
"typical unit" calibration) and writes them.  The rebuilt firmware reads,
keeps and writes this record bit-compatibly, so the per-unit factory
calibration survives switching between stock and rebuilt firmware
(golden-tested against the record produced by the original code).

## Firmware update path

* App side: `C0` → `cmd_C0_boot` (0x0800C794) sets the request byte, calls
  `settings_save`, waits 10 ms, `NVIC_SystemReset`.
* Joy-IT ReadMe: *"press and hold the Home button while connecting… the
  device should now appear as a storage device. Copy the new firmware file
  to this storage device"*.
* Consequently the rebuilt firmware is a drop-in application: linked at
  0x08007800, raw `.bin`, same settings record, same `C0` command.  The
  bootloader is never written, so the stock firmware can always be
  re-installed the same way.

## Differences of the rebuilt firmware (intentional)

* honest readings: the stock display snaps Vout to Vset within ±50 mV and
  Iout to Iset in CC; rebuilt shows what it measures (moving average,
  0.26 s window; protections use a 4 ms window).
* protections run at 500 Hz in the ADC interrupt (stock: in the UI loop),
  with 3-sample persistence (6 ms); REP needs 50 ms persistence.
* back-feed REP additionally requires Vout > Vset + 1 V (avoids trips at
  very low set-points); it latches instead of auto-restarting the output.
* ADC clock 18 MHz (stock 36 MHz, above the 28 MHz data-sheet limit).
* the update-request flag is cleared by the application on start-up.
* settings are written only when they actually changed.
* all faults (HardFault, BusFault, …) switch the power path off and reset.
* new read-only protocol items `E9` (firmware id) and `EA` (calibration).

## Open points

* Function of PA15 (driven high), PF7 (driven low), the exact role of the
  TMR2 400 kHz drive and the TMR10 "bias" PWM – reproduced 1:1, not needed
  to be understood.
* Which panel key the bootloader treats as "Home" (likely K1 MENU).
* The factory calibration procedure over USART1 (SCPI load) is not
  implemented in the rebuilt firmware; calibration data is only preserved.
* Nothing was tested on real hardware – see the README.
