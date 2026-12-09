#!/usr/bin/env python3
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
# vectors.py [divu|mac]...: Ymir's own SH-2 test vectors (its tests' sh2_divu_testdata.inc and
# sh2_macwl_testdata.inc) as SH-2 check cases, run through Yabanjin's interpreter and recompiler
# and, where built, through the references (mdfn, ymir). Prints, per runner, how many cases end
# with the vectors' values and the first that don't. Exits 1 if any of Yabanjin's runs differ.
# SH2_REFS=1 also runs the references, where built (build.sh mdfn ymir).
#   divu: each vector's 32-bit and 64-bit division, by writes to the divider's registers and reads
#         back of all of them
#   mac:  each vector's MAC.L and MAC.W
# The vectors come from Ymir (GPL-3.0) at a fixed commit, fetched into $CHECKS_OUT/ymir-tests on
# first use. YMIR_TESTS names another folder holding the four files.
import os, re, sys, urllib.request
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sh2case import *

YMIR_COMMIT = 'ff9353790c191752a4d3dc19b9056c666acaf70a'
YMIR_URL = f'https://raw.githubusercontent.com/StrikerX3/Ymir/{YMIR_COMMIT}/tests/ymir-core-tests/src/hw/sh2/'
FILES = ('sh2_divu_tests.cpp', 'sh2_divu_testdata.inc', 'sh2_macwl_tests.cpp', 'sh2_macwl_testdata.inc')
T = os.environ.get('YMIR_TESTS') or os.path.join(os.path.dirname(OUT), 'ymir-tests', YMIR_COMMIT[:12])


def fetch():
    os.makedirs(T, exist_ok=True)
    for f in FILES:
        if not os.path.exists(f'{T}/{f}'):
            with urllib.request.urlopen(YMIR_URL + f, timeout=60) as r:
                data = r.read()
            with open(f'{T}/{f}.part', 'wb') as o:
                o.write(data)
            os.replace(f'{T}/{f}.part', f'{T}/{f}')


END = words(0xAFFE, 0x0009)  # bra . ; nop


def numbers(text):
    return [int(x, 16) if x.startswith('0x') else int(x) for x in re.findall(r'0x[0-9A-Fa-f]+|\b\d+\b', text)]


def divu_cases():
    text = open(f'{T}/sh2_divu_tests.cpp').read()
    head = text[text.index('constexpr auto testdata'):text.index('#include "sh2_divu_testdata.inc"')]
    text = head + open(f'{T}/sh2_divu_testdata.inc').read()
    cases, expect = [], {}
    for m in re.finditer(r'TestData\{\.input = \{(.*?)\},\s*\.output32 = \{(.*?)\},\s*\.output64 = \{(.*?)\}\}', text, re.S):
        i, o32, o64 = (numbers(g) for g in m.groups())
        # fields: DVSR DVDNT DVDNTL DVDNTH DVDNTUL DVDNTUH DVCR
        for wide, o in ((0, o32), (1, o64)):
            reg = [0] * NREG
            reg[1] = 0xFFFFFF00
            reg[2], reg[3], reg[4], reg[5], reg[6], reg[7] = i[0], i[6], i[3], i[2], i[4], i[5]
            reg[15] = CODE + 0x3000
            reg[SR] = 0xF0
            reg[PC] = CODE
            prog = words(0x2122,                       # mov.l r2,@r1        DVSR
                         0x1132,                       # mov.l r3,@(8,r1)    DVCR
                         0x1167,                       # mov.l r6,@(28,r1)   DVDNTUL
                         0x1176,                       # mov.l r7,@(24,r1)   DVDNTUH
                         0x1144,                       # mov.l r4,@(16,r1)   DVDNTH
                         0x1155 if wide else 0x1151,   # mov.l r5,@(20,r1)   DVDNTL, or @(4,r1) DVDNT
                         0x6812, 0x5911, 0x5A12, 0x5B14, 0x5C15, 0x5D16, 0x5E17)  # R8-R14: the registers read back
            id = len(cases)
            cases.append(Case(id, reg, {CODE: prog + END}, CODE + len(prog), flags=F_DIVU))
            expect[id] = ({8: o[0], 9: o[1], 10: o[6], 11: o[3], 12: o[2], 13: o[5], 14: o[4]},
                          f'{"64" if wide else "32"}-bit DVSR={i[0]:08X} dividend={i[3]:08X}:{i[2]:08X} DVCR={i[6]:X}' if wide else
                          f'32-bit DVSR={i[0]:08X} dividend={i[2]:08X} DVCR={i[6]:X}')
    return cases, expect


def mac_cases():
    text = open(f'{T}/sh2_macwl_tests.cpp').read()
    head = text[text.index('constexpr auto testdata'):text.index('#include "sh2_macwl_testdata.inc"')]
    text = head + open(f'{T}/sh2_macwl_testdata.inc').read()
    cases, expect = [], {}
    for m in re.finditer(r'TestData\{(.*?)\}', text):
        rn, rm, mac, s, macw, macl = numbers(m.group(1))
        for long, out in ((1, macl), (0, macw)):
            a1, a2 = CODE + 0x1000, CODE + 0x1100
            reg = [0] * NREG
            reg[1], reg[2] = a1, a2
            reg[15] = CODE + 0x3000
            reg[SR] = 0xF0 | (s << 1)
            reg[MACH], reg[MACL] = mac >> 32, mac & 0xFFFFFFFF
            reg[PC] = CODE
            prog = words(0x021F if long else 0x421F)  # mac.l / mac.w @r1+,@r2+
            mem = {CODE: prog + END, a1: longs(rm) if long else words(rm), a2: longs(rn) if long else words(rn)}
            id = len(cases)
            cases.append(Case(id, reg, mem, CODE + len(prog)))
            step = 4 if long else 2
            expect[id] = ({1: a1 + step, 2: a2 + step, MACH: out >> 32, MACL: out & 0xFFFFFFFF},
                          f'MAC.{"L" if long else "W"} {rn if long else rn & 0xFFFF:X} * {rm if long else rm & 0xFFFF:X} + {mac:016X} S={s}')
    return cases, expect


def check(name, cases, expect, res, show=6):
    bad = []
    for c in cases:
        r = res.get(c.id)
        want, what = expect[c.id]
        if r is None or r.status != S_OK:
            bad.append((c.id, what, STATUS[r.status] if r else 'no result'))
            continue
        diff = [f'{REGNAMES[k]}={r.reg[k]:08X} (vector {v:08X})' for k, v in sorted(want.items()) if r.reg[k] != v]
        if diff:
            bad.append((c.id, what, ', '.join(diff)))
    print(f'  {name:26} {len(cases) - len(bad):6} of {len(cases)} as the vectors')
    for id, what, why in bad[:show]:
        print(f'      case {id}: {what}: {why}')
    if len(bad) > show:
        print(f'      ... and {len(bad) - show} more')
    return bad


def main():
    sets = sys.argv[1:] or ['divu', 'mac']
    os.makedirs(f'{OUT}/vectors', exist_ok=True)
    if not os.environ.get('YMIR_TESTS'):
        fetch()
    failed = 0
    for s in sets:
        cases, expect = divu_cases() if s == 'divu' else mac_cases()
        path = f'{OUT}/vectors/{s}.cases'
        write_cases(path, cases)
        print(f'{s}: {len(cases)} cases from Ymir\'s vectors')
        for ref in ('ymir', 'mdfn'):
            if os.environ.get('SH2_REFS') and os.path.exists(f'{OUT}/{ref}'):
                check({'ymir': 'Ymir', 'mdfn': 'Mednafen'}[ref], cases, expect, run_ref(ref, path, f'{OUT}/vectors/{s}.{ref}'))
        res, err = run_yab(path, f'{OUT}/vectors/{s}.yab')
        if err.strip():
            print('  ' + '\n  '.join(err.strip().splitlines()[:8]))
        for run in YAB_RUNS:
            failed += len(check('Yabanjin ' + YAB_NAMES[run], cases, expect, res[run]))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
