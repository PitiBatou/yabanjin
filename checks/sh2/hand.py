#!/usr/bin/env python3
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# hand.py: SH-2 programs written by hand, one set for each recompiler fault the random programs
# found. sh2check.py hand runs them through Yabanjin's SH-2 and compares each end state with the
# one Mednafen's and Ymir's SH-2 agree on (digests/hand-SET.txt.gz).
#
# The sets, each named after what its programs have in common:
#   dsentry   a branch into a delay slot: its own (displacement -1) or the next branch's
#   dsmul     the same with multiplies and MACH, MACL in the slot
#   pcrel     MOV.W, MOV.L @(disp,PC) and MOVA in the delay slot of every kind of jump
#   prslot    BSR, BSRF and JSR with PR read or written in the delay slot
#   stale     a subroutine whose RTS follows, in the listing, an LDS of a constant and a gap
#   macslot   MAC.L and MAC.W in a delay slot
#   rmwconst  TAS.B at an address known when the block is compiled
#   sameidx   MOV Rn,@-Rn and MOV @Rm+,Rm with the register a constant
#   illegal   undefined opcodes with a handler that steps over them
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sh2case import *
from sh2asm import I

W = lambda t, **f: I(t).enc(**f)
N = 0x0009
END = [0xAFFE, N]
D = CODE+0x1200    # data in the program's window
H = 0x05C10100     # the window read and written through handlers
T = CODE+0x20


def case(id, prog, reg=None, mem=None, lits=()):
    """A program from its words, END after them; lits are longs at CODE+0x100"""
    r = [0]*NREG
    r[15] = CODE+0x3000; r[SR] = 0xF0; r[GBR] = CODE+0x1100; r[VBR] = CODE+0x800; r[PC] = CODE
    for k, v in (reg or {}).items():
        r[k] = v
    blocks = {CODE: words(*(list(prog)+END))}
    if lits:
        blocks[CODE+0x100] = longs(*lits)
    blocks.update(mem or {})
    c = Case(id, r, blocks, CODE+2*len(prog))
    c.code_end = CODE+2*len(prog)+4; c.labels = {}
    return c


def at(prog, a, w):
    prog[a//2] = w


ML = lambda n, d: W('mov.l @({d4},PC),R{n}', n=n, d=d)
MW = lambda n, d: W('mov.w @({d2},PC),R{n}', n=n, d=d)
MA = lambda d: W('mova @({d4},PC),R0', d=d)
BRA = lambda frm, to: 0xA000 | (((to-(frm+4))//2) & 0xFFF)
BSR = lambda frm, to: 0xB000 | (((to-(frm+4))//2) & 0xFFF)


def dsentry():
    cs = []
    slots = ((W('rotr R{n}', n=14), {14: 3}), (W('cmp/pz R{n}', n=3), {3: 5}), (W('shll R{n}', n=4), {4: 0x80000001}),
             (W('dt R{n}', n=5), {5: 1}), (W('addc R{m},R{n}', m=5, n=6), {5: 0xFFFFFFFF, 6: 1}),
             (W('tas.b @R{n}', n=2), {2: D}), (W('tas.b @R{n}', n=2), {2: H}),
             (W('and.b #{i},@(R0,GBR)', i=0x5A), {0: 4}), (W('sett'), {}), (W('clrt'), {}))
    for slot, reg in slots:
        for sr in (0xF0, 0xF1):
            for pre in ([0xAFFF, slot], [0x8FFF, slot], [0x8DFF, slot], [0x8F02, N, N, 0x8F01, slot, N],
                        [0x8D02, N, N, 0x8D01, slot, N], [0xA002, N, N, 0xA001, slot, N]):
                r = {SR: sr, GBR: D}; r.update(reg)
                cs.append(case(len(cs), pre+[N]*4, r, {D: b'\x00\x80\x33\x44\x55\x66', H: b'\x00'}))
    return cs


def dsmul():
    cs = []
    slots = (W('dmulu.l R{m},R{n}', m=11, n=0), W('dmuls.l R{m},R{n}', m=11, n=0), W('mul.l R{m},R{n}', m=11, n=0),
             W('muls.w R{m},R{n}', m=11, n=0), W('mulu.w R{m},R{n}', m=11, n=0), W('dmulu.l R{m},R{n}', m=12, n=12),
             W('sts MACL,R{n}', n=3), W('lds R{m},MACH', m=11), W('clrmac'), W('add R{m},R{n}', m=11, n=12), W('mov R{m},R{n}', m=11, n=3))
    reg = {4: 0x7FFFFFFF, 5: 0x1234, 6: 3, 11: 0x10001, 12: 0xFFFF0003, MACH: 0x11, MACL: 0x22}
    for slot in slots:
        for sr in (0xF0, 0xF1):
            # SR, MACL or a register changed before the branch, then a jump with a multiply in its slot
            for before in (N, W('addv R{m},R{n}', m=4, n=6), W('lds R{m},MACL', m=5), W('add R{m},R{n}', m=5, n=11)):
                for pre in ([0xAFFF, slot], [0x8FFF, slot], [0x8DFF, slot], [0x8F02, N, N, 0x8F01, slot, N], [0x8D02, N, N, 0x8D01, slot, N],
                            [0xA002, N, N, 0xA001, slot, N], [0x8F02, N, N, 0xA001, slot, N], [0x8D02, N, N, 0xA001, slot, N]):
                    prog = [before]+pre+[N]
                    lit = ((len(prog)*2+4) & ~3) + 4
                    prog += [ML(0, 1), W('jmp @R{m}', m=0), W('muls.w R{m},R{n}', m=6, n=0)]
                    while len(prog)*2 < lit:
                        prog.append(N)
                    end = len(prog)*2 + 4
                    prog += [(CODE+end) >> 16, (CODE+end) & 0xFFFF]
                    r = dict(reg); r[SR] = sr
                    cs.append(case(len(cs), prog, r))
    return cs


def pcrel():
    cs = []
    pad = [N]*20
    data = {CODE+0x40: bytes(range(1, 0x41))}
    for slot in (ML(4, 3), MW(4, 5), MA(2), ML(4, 0), MW(4, 0), MA(0)):
        pre = [W('mov.l @R{m},R{n}', m=10, n=9)]
        tab = dict(data); tab[CODE+0x1100] = longs(T)
        for br in (W('jmp @R{m}', m=9), W('jsr @R{m}', m=9)):
            cs.append(case(len(cs), pre+[br, slot]+pad, {10: CODE+0x1100}, tab))
        cs.append(case(len(cs), pre+[W('lds R{m},PR', m=9), W('rts'), slot]+pad, {10: CODE+0x1100}, tab))
        rel = dict(data); rel[CODE+0x1100] = longs(T-(CODE+2+4))
        cs.append(case(len(cs), pre+[W('braf R{m}', m=9), slot]+pad, {10: CODE+0x1100}, rel))
        cs.append(case(len(cs), [ML(9, (0x100-4)//4), W('jmp @R{m}', m=9), slot]+pad, {}, data, lits=[T]))
        cs.append(case(len(cs), [ML(9, (0x100-4)//4), W('lds R{m},PR', m=9), W('rts'), slot]+pad, {}, data, lits=[T]))
        for sr in (0xF0, 0xF1):
            for br in (0x8D00 | ((T-(CODE+4))//2), 0x8F00 | ((T-(CODE+4))//2)):
                cs.append(case(len(cs), [br, slot]+pad, {SR: sr}, data))
        cs.append(case(len(cs), [W('mov.l R{m},@-R{n}', n=15, m=8), W('mov.l R{m},@-R{n}', n=15, m=9), W('rte'), slot]+pad,
                       {8: 0xF0, 9: T}, data))
        # a subroutine called through a register; an LDS of a constant precedes its RTS in the listing only
        cs.append(case(len(cs), [ML(9, (0x100-4)//4), W('jsr @R{m}', m=9), N, BRA(6, 0x20), N,
                                 ML(3, (0x104-0xC)//4), W('lds R{m},PR', m=3), N, W('rts'), slot]+[N]*14,
                       {}, data, lits=[CODE+0x10, CODE+0x30]))
    return cs


def prslot():
    cs = []
    for r2const in (0, 1):
        for br, reg in ((W('bsrf R{m}', m=5), {5: 0x20}), (W('jsr @R{m}', m=5), {5: CODE+0x2C}), ('bsrfc', {}), ('jsrc', {}), ('bsr', {})):
            for slot in (W('lds.l @R{m}+,PR', m=2), W('lds R{m},PR', m=3), W('sts PR,R{n}', n=7), W('sts.l PR,@-R{n}', n=2),
                         W('mov.l @R{m}+,R{n}', m=2, n=6)):
                prog = [N]*(0x40//2)
                if r2const:
                    prog[0] = ML(2, (0x104-4)//4)
                if br == 'bsrfc':
                    prog[1] = W('mov #{s},R{n}', n=5, i=0x20); prog[4] = W('bsrf R{m}', m=5)
                elif br == 'jsrc':
                    prog[1] = ML(5, (0x100-4)//4); prog[4] = W('jsr @R{m}', m=5)
                elif br == 'bsr':
                    prog[4] = BSR(8, 0x2C)
                else:
                    prog[4] = br
                prog[5] = slot
                at(prog, 0x2C, W('sts PR,R{n}', n=8))
                r = {2: D, 3: 0x12345678}; r.update(reg)
                cs.append(case(len(cs), prog, r, {D-8: longs(0, 0, 0x0FDFC2A7, 0x11111111)}, lits=[CODE+0x2C, D]))
    # JSR and BSRF whose slot overwrites the jump's register with PR
    for br, r0 in ((W('jsr @R{m}', m=0), T), (W('bsrf R{m}', m=0), T-(CODE+4))):
        cs.append(case(len(cs), [br, W('sts PR,R{n}', n=0)]+[N]*20, {0: r0}))
    return cs


def stale():
    cs = []
    for write, read, reg in (
            (W('mov #{s},R{n}', n=4, i=5), W('mov R{m},R{n}', m=4, n=7), {}),
            (W('add #{s},R{n}', n=4, i=5), W('mov R{m},R{n}', m=4, n=7), {4: 7}),
            (W('mov.l @R{m}+,R{n}', m=14, n=4), W('mov R{m},R{n}', m=4, n=7), {14: D}),
            (W('sett'), W('movt R{n}', n=7), {}),
            (W('lds R{m},MACL', m=5), W('sts MACL,R{n}', n=7), {5: 0x1234}),
            (W('lds R{m},MACH', m=5), W('sts MACH,R{n}', n=7), {5: 0x1234}),
            (W('mov R{m},R{n}', m=5, n=4), W('mov R{m},R{n}', m=4, n=7), {5: 0x77}),
            (W('mov.l R{m},@-R{n}', m=5, n=4), W('mov R{m},R{n}', m=4, n=7), {4: D+8, 5: 0x99})):
        prog = [N]*(0xB0//2)
        # a long first block, so that the next block's first pass finds its literal a constant
        at(prog, 0x50, W('mov.l @R{m},R{n}', m=10, n=9)); at(prog, 0x52, W('jmp @R{m}', m=9))
        at(prog, 0x60, BSR(0x60, 0x80))
        at(prog, 0x64, read)                                # where the subroutine really returns
        at(prog, 0x66, ML(3, (0x8C-0x68)//4)); at(prog, 0x68, W('lds R{m},PR', m=3)); at(prog, 0x6A, W('rts'))
        at(prog, 0x80, write); at(prog, 0x82, W('rts'))     # the subroutine
        at(prog, 0x8C, (CODE+0x90) >> 16); at(prog, 0x8E, (CODE+0x90) & 0xFFFF)
        at(prog, 0x90, W('mov #{s},R{n}', n=4, i=0)); at(prog, 0x92, W('clrt')); at(prog, 0x94, W('clrmac'))
        r = {10: CODE+0x1100}; r.update(reg)
        cs.append(case(len(cs), prog, r, {CODE+0x1100: longs(CODE+0x60), D: longs(0xCAFE0001, 0xCAFE0002)}))
    return cs


def macslot():
    cs = []
    mem = {D: longs(0x7FFFFFFF, 0x00012345, 0xFFFF8000, 0x00007FFF), D+0x20: longs(0x00000003, 0x7FFF0002, 0x80000000, 0x00020003)}
    for mac in (W('mac.l @R{m}+,@R{n}+', m=6, n=7), W('mac.w @R{m}+,@R{n}+', m=6, n=7)):
        for sr in (0xF0, 0xF1, 0xF2):
            reg = {6: D, 7: D+0x20, 9: T, 10: T-(CODE+4), MACH: 0x11, MACL: 0x22, SR: sr, PR: T}
            for br in (W('jmp @R{m}', m=9), W('jsr @R{m}', m=9), W('braf R{m}', m=10), W('rts'), BRA(0, 0x20), BSR(0, 0x20),
                       0x8D00 | ((T-(CODE+4))//2), 0x8F00 | ((T-(CODE+4))//2)):
                cs.append(case(len(cs), [br, mac]+[N]*20, reg, mem))
    return cs


def rmwconst():
    cs = []
    for addr in (H, H+3, 0x00280010, D):
        cs.append(case(len(cs), [ML(10, (0x100-4)//4), W('tas.b @R{n}', n=10), W('movt R{n}', n=1), W('tas.b @R{n}', n=10),
                                 W('movt R{n}', n=2)], {}, {H: b'\x00\x11\x22\x00', 0x00280010: b'\x00', D: b'\x00'}, lits=[addr]))
    return cs


def sameidx():
    cs = []
    for size in 'bwl':
        cs.append(case(len(cs), [ML(9, (0x100-4)//4), W('mov.%s R{m},@-R{n}' % size, m=9, n=9), N], {}, {D: longs(0, 0, 0, 0)}, lits=[D+8]))
        for addr in (H+8, D+8):
            cs.append(case(len(cs), [ML(3, (0x100-4)//4), W('mov.%s @R{m}+,R{n}' % size, m=3, n=3), N], {},
                           {H: bytes(range(0x10, 0x20)), D: bytes(range(0x30, 0x40))}, lits=[addr]))
    return cs


def illegal():
    cs = []
    for op in (0xFFFF, 0xF000, 0x0000, 0x8300, 0x8A00, 0x8200, 0xFFE0, 0x8C00):
        prog = [N]*(0x80//2)
        prog[1] = op
        prog[2] = W('mov #{s},R{n}', n=2, i=1); prog[3] = W('mov #{s},R{n}', n=3, i=2)
        prog[4] = BRA(8, 0x80)
        # vector 4's handler steps over the opcode
        at(prog, 0x60, W('mov.l @R{m},R{n}', m=15, n=1)); at(prog, 0x62, W('add #{s},R{n}', n=1, i=2))
        at(prog, 0x64, W('mov.l R{m},@R{n}', m=1, n=15)); at(prog, 0x66, W('rte'))
        cs.append(case(len(cs), prog, {}, {CODE+0x810: longs(CODE+0x60)}))
    return cs


SETS = dict(dsentry=dsentry, dsmul=dsmul, pcrel=pcrel, prslot=prslot, stale=stale, macslot=macslot, rmwconst=rmwconst, sameidx=sameidx, illegal=illegal)

