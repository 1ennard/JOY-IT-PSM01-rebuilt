# JT-PSM01 PC protocol

USB CDC virtual COM port, VID `2E3C` / PID `5740` ("AT32 Virtual Com Port").
The baud rate is irrelevant (USB); the Joy-IT tool uses 8N1 with RTS set.

Sources: Joy-IT *Communication Protocol 2026-06-30* (PDF), the decompiled
Joy-IT Windows tool (`数控电源上位机` / "CNC power supply host", .NET 4.8,
classes `Command`, `CmdMoudle`, `Serial`, `SerialData`) and the stock firmware
V1.0.1 (`cmd_A1_read` 0x0801673C, `cmd_B1_write` 0x08016AA4, dispatch table
at RAM 0x20000010).

## Frame

```
host -> device : F1 <cmd> <item> <len> <data[len]> <chk>
device -> host : F0 <cmd> <item> <len> <data[len]> <chk>
chk = (item + len + sum(data)) & 0xFF
```

* `float` values are IEEE-754 **little endian** (the PDF prints its example
  `41 40 00 00` MSB first; on the wire 12.0 V is `00 00 40 41`).
* The firmware drops frames with a bad checksum.
* Everything except `C1` is ignored until a session is open (stock behaviour).

| cmd  | meaning | data |
|------|---------|------|
| `C1` | session: `01` online, `00` offline | item `00`, 1 byte |
| `A1` | read item | 1 byte (`00`) |
| `B1` | write item | float (4) or u8 (1) |
| `C0` | **enter firmware update** (undocumented) | item `00`, `01` |
| `B0` | baud rate (undocumented, ignored by the firmware) | 1 byte |

Device replies and reports always use cmd `A1`.

## Items

| item | name | type | r/w | notes |
|------|------|------|-----|-------|
| C0 | input voltage | float | r | |
| C1 | output set voltage | float | r/w | 0..30 V |
| C2 | output set current | float | r/w | 0..5.1 A |
| C3 | Vout, Iout, Pout | 3 x float | r | reported periodically: stock ~600 ms (measured), rebuilt 100 ms |
| C4 | temperature | float | r | °C, NTC 10k/β3950 |
| C5..D0 | presets M1..M6 (V, I, V, I, ...) | float | r/w | writing selects the group |
| D1 | OVP | float | r/w | 0..31 V |
| D2 | OCP | float | r/w | 0..5.1 A |
| D3 | OPP | float | r/w | 0..150 W |
| D4 | OTP | float | r/w | 0..99 °C |
| D5 | LVP (input under-voltage) | float | r/w | 5..30 V |
| D6 | brightness | u8 | r/w | 1..14 (backlight PWM = 30 x level / 500) |
| D7 | volume | u8 | r/w | 0..14, 0 = mute |
| D8 | metering on/off | u8 | r/w | off resets Ah/Wh |
| D9 | capacity | float | r | Ah |
| DA | energy | float | r | Wh |
| DB | output state | u8 | r/w | 1 = on |
| DC | protection state | u8 | r | 0 OK, 1 OVP, 2 OCP, 3 OPP, 4 OTP, 5 LVP/UVP, 6 REP (undocumented) |
| DD | regulation mode | u8 | r | 0 CC, 1 CV |
| DE | model | string | r | `JT-PSM01` (undocumented) |
| DF | hardware version | string | r | `V1.0` (undocumented) |
| E0 | firmware version | string | r | stock `V1.0`, rebuilt `V1.0.0-RB` (undocumented) |
| E1 | device address | u8 | r | always 1; the PC tool refuses the connection otherwise |
| E2 | max settable voltage | float | r | **Vin - 0.2 V** (buck stage) |
| E3 | max settable current | float | r | 5.1 |
| E4..E8 | max OVP, OCP, OPP, OTP, LVP | float | r | |
| E9 | firmware id | string | r | *PSM01-rebuilt only*: `PSM01-rebuilt 1.0.0` |
| EA | calibration | 24 x float | r | *PSM01-rebuilt only*: (k,b) for Vout meas, Vset PWM, Iout meas, Iset PWM, 3 segments each |
| FF | everything | 139 bytes | r | see below (undocumented) |

### `FF` bulk read (139 bytes)

| offset | content |
|--------|---------|
| 0 | Vin |
| 4, 8 | Vset, Iset |
| 12, 16, 20 | Vout, Iout, Pout |
| 24 | temperature |
| 28..75 | presets M1..M6 as (V, I) float pairs |
| 76, 80, 84, 88, 92 | OVP, OCP, OPP, OTP, LVP |
| 96, 97, 98 | brightness, volume, metering (u8) |
| 99, 103 | Ah, Wh |
| 107, 108, 109, 110 | output, protection, mode, address (u8) |
| 111, 115 | max V, max I |
| 119..135 | max OVP, OCP, OPP, OTP, LVP |

## Session flow (Joy-IT tool)

1. open port, send `F1 C1 00 01 01 02` (online)
2. send `F1 A1 E1 01 00 E2` until the address reply arrives (twice, 1 s apart)
3. send `B0` baud (with a stale checksum - a bug in `CmdMoudle.setContent`,
   so the firmware drops it), `DE`, `E0`, `DF`, `FF`
4. the firmware now reports `C3` periodically and `DB/DC/DD` on change
   (measured on stock V1.0.1, output on and off: `C0/C3/C4/E2/E3` together
   every ~600 ms, 589–658 ms; `D9/DA` not sent unsolicited; `DD` is sent
   **twice** per change; nothing unsolicited at session start. The rebuilt
   firmware sends `C3` every 100 ms and the rest every 1 s. See
   `docs/hardware-validation.md`.)
5. on disconnect send `F1 C1 00 01 00 01`; the firmware then saves settings

While a session is open the front panel is locked except for the POWER key.

## Firmware update command

`F1 C0 00 01 01 02` (the "BOOT" button in the Joy-IT tool, which tells the
user to *"put the firmware into the U disk"*).  The firmware writes
`0x6601` into halfword 0 of the settings page (magic `0x66`, low byte = update
request), waits 10 ms and resets.  The bootloader sees the flag and exposes
a USB drive; copying the `.bin` onto it installs it.  See
[flashing.md](flashing.md).
