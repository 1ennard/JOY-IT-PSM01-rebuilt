# Reverse-engineering toolkit

Reproduces the analysis in [docs/reverse-engineering.md](../../docs/reverse-engineering.md).

```
./fetch_artifacts.sh                           # download + verify Joy-IT files into work/
pip install unicorn pillow                     # emulator
python3 psm01_emu.py work/fw/APP_JT-PSM01_V1.0.1_260709.bin --png stock.png --log stock.log
python3 rwdata.py work/fw/APP_JT-PSM01_V1.0.1_260709.bin rwdata.bin   # Keil RW-data decompression
python3 make_fixtures.py work/fw/APP_JT-PSM01_V1.0.1_260709.bin ../../firmware/test/fixtures
```

| script | purpose |
|--------|---------|
| `fetch_artifacts.sh` | download firmware, PC software and PDFs from joy-it.net, check SHA-256 |
| `psm01_emu.py` | board-level Unicorn emulator: AT32F415 peripheral stubs, MMIO write log, ST7789 decoder → PNG.  Works for the stock and the rebuilt image (`--ms-addr` = address of a ms counter to auto-advance) |
| `rwdata.py` | decompress the Keil `__decompress` RW region (0x08028924 → 0x20000000) |
| `callfn.py` | run a single firmware routine with arguments (identifies soft-float helpers, checks formulas) |
| `make_fixtures.py` | execute the original settings writer and set-point converters → golden test data |
| `decompile.py` + `names.txt` | angr decompiler for selected functions with recovered names: `python decompile.py FW.bin 0x0800b008` |

Notes on the emulator: peripherals are mapped with Unicorn `mmio_map`
callbacks.  Plain memory hooks are *not* used because a hook firing inside
a Thumb `IT` block corrupts Unicorn's IT state (observed as a skipped `TBB`).

The PC software decompiles cleanly with ILSpy:
`ilspycmd -p -o out "work/pcsw/Release/Joy-IT JT-PSM01.exe"`.
