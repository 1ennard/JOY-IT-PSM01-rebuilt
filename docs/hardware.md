# JT-PSM01 hardware map

Everything here was recovered from the stock application image V1.0.1
(`APP_JT-PSM01_V1.0.1_260709.bin`, SHA-256 `f67353ee…bbcc187`) by static
analysis and by emulating its initialisation (`tools/re/psm01_emu.py` logs
every peripheral write).  No board was opened; pin functions are inferred from
how the firmware drives them.

## MCU and memory

* Artery **AT32F415xC** (Cortex-M4 without FPU, 256 KiB flash, 32 KiB SRAM).
  Evidence: vector table with OTGFS1 at IRQ 67, USB string "AT32 Virtual Com
  Port", RAM top use, flash page at 0x0803FC00.
* Clock: HICK 8 MHz / 2 × 36 = **144 MHz**; AHB 144, APB1 72, APB2 72 MHz,
  USB 48 MHz (PLL / 3).
* Flash map

| range | content |
|-------|---------|
| 0x08000000 – 0x080077FF | Joy-IT USB mass-storage bootloader (30 KiB, not in the download) |
| 0x08007800 – … | application (stock image 136 424 bytes, Keil MDK, compressed RW data) |
| 0x0803F800 – 0x0803FFFF | settings sector (2 KiB); record of 200 halfwords at **0x0803FC00** |

## Pins

| pin | function | evidence |
|-----|----------|----------|
| PA0 | ADC1_IN0 – input voltage, × 14.3 | `0x0800D2C4` |
| PA1 | TMR2_CH2 – ~400 kHz drive, 180/361 duty while running, 0 when off | `output_on/off` |
| PA2 | ADC1_IN2 – output voltage sense (calibrated) | `0x0800C614` |
| PA3 | ADC1_IN3 – output current sense (calibrated) | `0x0800C4EC` |
| PA4 | ADC1_IN4 – NTC 10 kΩ/β 3950 to GND, 10 kΩ pull-up | `0x08010FF0` |
| PA5, PA7 | SPI1 SCK / MOSI – LCD (half-duplex TX, mode 3, 36 MHz) | |
| PA6 | SPI1 MISO (unused, pull-down) | |
| PA9, PA10 | USART1 9600 8N1 – factory calibration port; firmware sends SCPI `*IDN?`, `LOAD:MODE CC`, `LOAD:CURR %f` to an electronic load | strings at 0x08008070 |
| PA11, PA12 | USB OTGFS (VBUS sensing disabled, GCCFG = 0x002D0000) | |
| PA15 | output, driven high at start-up (function unknown) | `0x0800AB00` |
| PB0 | LCD RESET | |
| PB1 | ADC1_IN9 – CC/CV sense: > 2.8 V ⇒ CV | `0x08011170` (verified by execution) |
| PB2 | LCD CS (held low) | |
| PB3, PB4, PB5, PB13, PB7, PC15 | keys K1 MENU, K2 GROUP, K3 ◀, K4 ▶, K5 SET, K6 POWER (active low, pull-up) | key table RAM 0x200003A4 |
| PB6 | TMR4_CH1 – LCD backlight, 2 kHz, CCR = 30 × level | `cmd_B1` item D6 |
| PB8 | TMR10_CH1 – 20 kHz bias PWM: 2484 at init, 2491 running, 1800 stopped | |
| PB9 | TMR4_CH4 – buzzer, 2 kHz, CCR = 5 × volume | `0x08009E00` |
| PB10 | LCD D/C | |
| PB11 | converter enable | `output_on/off` |
| PB12 | output switch | `output_on/off` |
| PB14 | TMR9_CH1 (remap) – **voltage set-point PWM-DAC**, 7.2 kHz, 0..20000 | `set_vset_pwm` 0x0801510C |
| PB15 | TMR9_CH2 (remap) – **current set-point PWM-DAC** | `set_iset_pwm` 0x0801505C |
| PC13, PC14 | rotary encoder A/B (EXINT both edges, pull-down) | `0x0801ACD0` |
| PF6 | USB VBUS sense, low = cable present (pull-up) | `0x080118C4` |
| PF7 | output, low at start-up (function unknown) | |

JTAG is disabled (SWD only) so PB3/PB4/PA15 can be GPIOs.

## Final configuration registers (stock = rebuilt)

```
GPIOA CFGLR 98900090  CFGHR 14444894      GPIOB CFGLR 89888101  CFGHR 99811199
GPIOC CFGHR 888xxxxx                      GPIOF CFGLR 18xxxxxx
IOMUX REMAP3 = 2 (TMR9 -> PB14/15)  REMAP7 = 0x00020000 (SWD only)  EXINTC4 = 0x0220
TMR9  PR 20000 DIV 0    CM1 7878 CCTRL 0077   (CH1 Vset, CH2 Iset)
TMR2  PR 360   DIV 0    CM1 7800 CCTRL 0070   (CH2 drive)
TMR10 PR 3600  DIV 1    CM1 0078 CCTRL 0007   (CH1 bias)
TMR4  PR 500   DIV 143  CM1 0078 CM2 7800 CCTRL 7007 (CH1 backlight, CH4 buzzer)
TMR1  PR 1     DIV 14399 CM1 0060 C1DT 1      (ADC trigger 5 kHz)
ADC1  CTRL1 0100 (scan)  SPT2 38007FC7  OSQ1 len 5  OSQ3 ch 0,2,3,4,9  ext. trigger TMR1 CH1
DMA1 CH1 circular 50 x 16 bit, flexible request ADC1, IRQ on full transfer (500 Hz)
SPI1  CTRL1 C347
```

`firmware/test/emu_smoke.py` checks the rebuilt image against these values
on every build.

## Power stage control (stock routines and the rebuilt equivalents)

The power stage is analogue: two PWM-DACs set the voltage and current loop
references, the MCU only enables/disables and supervises.

* **switch on** (`0x0801A720`): PB11 = 1, TMR2 CH2 = 180, wait 1 ms,
  write Vset/Iset PWM, TMR10 CH1 = 2491, PB12 = 1, 800 ms protection blanking.
  Before switching on Vset is limited to Vin − 0.2 V (it is a buck converter).
* **switch off** (`0x08018D14`): Vset PWM = counts(0 V) = 0, Iset PWM =
  counts(0 A) ≈ 1075, TMR2 CH2 = 0, PB11 = 0, TMR10 CH1 = 1800, PB12 = 0.
* **large step down** (Vnew + 3 V < Vold, `0x0800ABF0` / `0x08010E14`):
  drive off + bias 1800 for 80 ms, on 50 ms, off 100 ms, on again.

### Set-point calibration (piecewise linear, from the settings record)

`counts = trunc(x · k + b)`; segment 0 if x ≤ 5 V (2 A), 1 if ≤ 15 V (3 A),
else 2.  Factory defaults of the stock firmware:

| | seg 0 | seg 1 | seg 2 |
|-|-------|-------|-------|
| Vset → TMR9 CH1 | 554.53 V⁻¹, −41.93 | 554.37, −41.13 | 554.27, −39.55 |
| Iset → TMR9 CH2 | 3528.78 A⁻¹, +1075.74 | 3529.65, +1074.77 | 3527.59, +1081.65 |

### Measurement

ADC samples (5 kHz scan, 10 scans per DMA block) → pin volts `raw·3.3/4096`.

| quantity | formula |
|----------|---------|
| Vin | Vpin(PA0) × 14.3 |
| Vout | Vpin(PA2) · k + b, segment chosen by Vset (k ≈ 10.976, b ≈ −0.008) |
| Iout | Vpin(PA3) · k + b, segment 0 if Vpin < 0.5958 V (k ≈ 1.900, b ≈ −0.333); forced 0 when off |
| T | R = 10k·V/(3.3−V); T = 1/(1/298.15 + ln(R/10k)/3950) − 272.65 |
| mode | Vpin(PB1) > 2.8 V ⇒ CV else CC |

### Protections (stock order)

OVP Vout > OVP + 0.0089 V · OCP Iout > OCP · OPP P > OPP · OTP T > OTP ·
LVP Vin < LVP (blocks the output, clears itself) · REP: in CC with Iset >
0.08 A the current exceeds 2 × Iset (Iset < 0.5 A) or 1.1 × Iset, or Vout >
1.5 × Vset for 300 ms (back-feed).  A trip beeps at volume 10 and switches
the output off.

## Display

ST7789 320 × 240, RGB565, SPI mode 3; init sequence (captured):
`11`, `36 00`, `3A 05`, `B2 0C 0C 00 33 33`, `B7 35`, `BB 28`, `C0 2C`, `C2 01`,
`C3 0B`, `C4 20`, `C6 0F`, `D0 A4 A1`, `E0 …`, `E1 …`, `29`, then `36 60`
(landscape).
