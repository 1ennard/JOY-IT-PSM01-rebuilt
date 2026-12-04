#!/bin/sh
# Download the Joy-IT JT-PSM01 files analysed by this project into
# tools/re/work/ and verify them.  Nothing from Joy-IT is redistributed in
# this repository.
set -eu
cd "$(dirname "$0")"
mkdir -p work && cd work
B="https://joy-it.net/files/files/Produkte/JT-PSM01"
fetch() { [ -f "$2" ] || curl -fsSL -A "Mozilla/5.0" -o "$2" "$B/$1"; }
# GNU sha256sum reads the list from stdin; the macOS one does not
if sha256sum --version 2>/dev/null | grep -q GNU; then sumcheck() { sha256sum -c; }
else sumcheck() { shasum -a 256 -c; }; fi
fetch "APP_JT-PSM01_V1.0.1_260709.zip" fw.zip
fetch "JT-PSM01-PC%20Software.zip" pcsw.zip
fetch "JT-PSM01_Communication-Protocol_2026-06-30.pdf" protocol.pdf
fetch "JT-PSM01_Manual_2026-09-18.pdf" manual.pdf
sumcheck <<SUMS
ed0ebac564c485e7cb374560ce152ba8a24108d05d4b8caf2cac0e667eb51358  fw.zip
957c9471940b239c36b79d9fd6b569e8fd302b5cf6649b17e61d0435bc87a1b8  pcsw.zip
ac32c79d96ca0a0c0d509effe884f93cc80c930951b02669cabaf4c1a1259718  protocol.pdf
f3959bc7db8251c2eb0fa71531d8101b0b5b2d4f8eb888c56b4c249c32d7cba3  manual.pdf
SUMS
unzip -oq fw.zip -d fw
unzip -oq pcsw.zip -d pcsw
sumcheck <<SUMS
f67353ee4bdd8c2bc9f2a6ceb282cc120d08cef4108acb08e4b51b08ebbcc187  fw/APP_JT-PSM01_V1.0.1_260709.bin
SUMS
echo "stock firmware: $(pwd)/fw/APP_JT-PSM01_V1.0.1_260709.bin"
