#!/usr/bin/env python3
"""Decompile functions of the PSM01 app image with angr.

usage: dec.py FIRMWARE.bin ADDR [ADDR...]   (addresses in hex, thumb bit optional)
Caches the CFG in dec.cfg.pkl next to this script.
"""
import sys, os, pickle, logging
logging.disable(logging.WARNING)
import angr
from angr.analyses.decompiler.decompilation_options import get_structurer_option

FW = sys.argv[1]
BASE = 0x08007800
here = os.path.dirname(os.path.abspath(__file__))

proj = angr.Project(FW, main_opts={'backend': 'blob', 'arch': 'ARMCortexM',
                                    'base_addr': BASE, 'entry_point': 0x08007a71},
                    auto_load_libs=False)
names = {}
nf = os.path.join(here, 'names.txt')
if os.path.exists(nf):
    for line in open(nf):
        p = line.split()
        if len(p) >= 2:
            names[int(p[0], 16) & ~1] = p[1]

cfg = proj.analyses.CFGFast(normalize=True, data_references=True,
                            function_starts=[a | 1 for a in names] or None,
                            force_complete_scan=False)
for a, n in names.items():
    f = cfg.kb.functions.function(addr=a | 1) or cfg.kb.functions.function(addr=a)
    if f is not None:
        f.name = n

for arg in sys.argv[2:]:
    a = int(arg, 16)
    f = cfg.kb.functions.function(addr=a | 1) or cfg.kb.functions.function(addr=a & ~1)
    if f is None:
        print('// no function at', arg)
        continue
    try:
        dec = proj.analyses.Decompiler(f, cfg=cfg.model)
        print('// ===== %s @ %#x' % (f.name, f.addr & ~1))
        print(dec.codegen.text if dec.codegen else '// (no output)')
    except Exception as e:
        print('// decompile failed for %s: %r' % (arg, e))
