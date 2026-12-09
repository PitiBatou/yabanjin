# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
# The SH-2 check: the SH-2's instructions as bit patterns, for the generator (encode) and for reports
# (disassemble). One table serves both. Fields: n and m registers, d a displacement, i an
# immediate. The third column is what the generator may do with the entry:
#   alu   registers only (results in Rn or T, MACH, MACL)
#   r0    as alu, with R0 implied
#   sys   moves to and from SR, GBR, VBR, MACH, MACL, PR
#   mem   reads or writes memory: built by the generator's own gadgets
#   br    branches: built by the generator's own gadgets
#   none  never generated (SLEEP)

TABLE = [
    ('0110nnnnmmmm0011', 'mov R{m},R{n}', 'alu'),
    ('1110nnnniiiiiiii', 'mov #{s},R{n}', 'alu'),
    ('0011nnnnmmmm1100', 'add R{m},R{n}', 'alu'),
    ('0111nnnniiiiiiii', 'add #{s},R{n}', 'alu'),
    ('0011nnnnmmmm1110', 'addc R{m},R{n}', 'alu'),
    ('0011nnnnmmmm1111', 'addv R{m},R{n}', 'alu'),
    ('0010nnnnmmmm1001', 'and R{m},R{n}', 'alu'),
    ('11001001iiiiiiii', 'and #{i},R0', 'r0'),
    ('10001000iiiiiiii', 'cmp/eq #{s},R0', 'r0'),
    ('0011nnnnmmmm0000', 'cmp/eq R{m},R{n}', 'alu'),
    ('0011nnnnmmmm0010', 'cmp/hs R{m},R{n}', 'alu'),
    ('0011nnnnmmmm0011', 'cmp/ge R{m},R{n}', 'alu'),
    ('0011nnnnmmmm0110', 'cmp/hi R{m},R{n}', 'alu'),
    ('0011nnnnmmmm0111', 'cmp/gt R{m},R{n}', 'alu'),
    ('0100nnnn00010101', 'cmp/pl R{n}', 'alu'),
    ('0100nnnn00010001', 'cmp/pz R{n}', 'alu'),
    ('0010nnnnmmmm1100', 'cmp/str R{m},R{n}', 'alu'),
    ('0010nnnnmmmm0111', 'div0s R{m},R{n}', 'alu'),
    ('0000000000011001', 'div0u', 'alu'),
    ('0011nnnnmmmm0100', 'div1 R{m},R{n}', 'alu'),
    ('0011nnnnmmmm1101', 'dmuls.l R{m},R{n}', 'alu'),
    ('0011nnnnmmmm0101', 'dmulu.l R{m},R{n}', 'alu'),
    ('0100nnnn00010000', 'dt R{n}', 'alu'),
    ('0110nnnnmmmm1110', 'exts.b R{m},R{n}', 'alu'),
    ('0110nnnnmmmm1111', 'exts.w R{m},R{n}', 'alu'),
    ('0110nnnnmmmm1100', 'extu.b R{m},R{n}', 'alu'),
    ('0110nnnnmmmm1101', 'extu.w R{m},R{n}', 'alu'),
    ('0000nnnnmmmm0111', 'mul.l R{m},R{n}', 'alu'),
    ('0010nnnnmmmm1111', 'muls.w R{m},R{n}', 'alu'),
    ('0010nnnnmmmm1110', 'mulu.w R{m},R{n}', 'alu'),
    ('0110nnnnmmmm1011', 'neg R{m},R{n}', 'alu'),
    ('0110nnnnmmmm1010', 'negc R{m},R{n}', 'alu'),
    ('0110nnnnmmmm0111', 'not R{m},R{n}', 'alu'),
    ('0010nnnnmmmm1011', 'or R{m},R{n}', 'alu'),
    ('11001011iiiiiiii', 'or #{i},R0', 'r0'),
    ('0100nnnn00100100', 'rotcl R{n}', 'alu'),
    ('0100nnnn00100101', 'rotcr R{n}', 'alu'),
    ('0100nnnn00000100', 'rotl R{n}', 'alu'),
    ('0100nnnn00000101', 'rotr R{n}', 'alu'),
    ('0100nnnn00100000', 'shal R{n}', 'alu'),
    ('0100nnnn00100001', 'shar R{n}', 'alu'),
    ('0100nnnn00000000', 'shll R{n}', 'alu'),
    ('0100nnnn00001000', 'shll2 R{n}', 'alu'),
    ('0100nnnn00011000', 'shll8 R{n}', 'alu'),
    ('0100nnnn00101000', 'shll16 R{n}', 'alu'),
    ('0100nnnn00000001', 'shlr R{n}', 'alu'),
    ('0100nnnn00001001', 'shlr2 R{n}', 'alu'),
    ('0100nnnn00011001', 'shlr8 R{n}', 'alu'),
    ('0100nnnn00101001', 'shlr16 R{n}', 'alu'),
    ('0011nnnnmmmm1000', 'sub R{m},R{n}', 'alu'),
    ('0011nnnnmmmm1010', 'subc R{m},R{n}', 'alu'),
    ('0011nnnnmmmm1011', 'subv R{m},R{n}', 'alu'),
    ('0110nnnnmmmm1000', 'swap.b R{m},R{n}', 'alu'),
    ('0110nnnnmmmm1001', 'swap.w R{m},R{n}', 'alu'),
    ('0010nnnnmmmm1000', 'tst R{m},R{n}', 'alu'),
    ('11001000iiiiiiii', 'tst #{i},R0', 'r0'),
    ('0010nnnnmmmm1010', 'xor R{m},R{n}', 'alu'),
    ('11001010iiiiiiii', 'xor #{i},R0', 'r0'),
    ('0010nnnnmmmm1101', 'xtrct R{m},R{n}', 'alu'),
    ('0000000000001000', 'clrt', 'alu'),
    ('0000000000011000', 'sett', 'alu'),
    ('0000000000101000', 'clrmac', 'alu'),
    ('0000nnnn00101001', 'movt R{n}', 'alu'),
    ('0000000000001001', 'nop', 'alu'),
    ('0100mmmm00001110', 'ldc R{m},SR', 'sys'),
    ('0100mmmm00011110', 'ldc R{m},GBR', 'sys'),
    ('0100mmmm00101110', 'ldc R{m},VBR', 'sys'),
    ('0100mmmm00001010', 'lds R{m},MACH', 'sys'),
    ('0100mmmm00011010', 'lds R{m},MACL', 'sys'),
    ('0100mmmm00101010', 'lds R{m},PR', 'sys'),
    ('0000nnnn00000010', 'stc SR,R{n}', 'sys'),
    ('0000nnnn00010010', 'stc GBR,R{n}', 'sys'),
    ('0000nnnn00100010', 'stc VBR,R{n}', 'sys'),
    ('0000nnnn00001010', 'sts MACH,R{n}', 'sys'),
    ('0000nnnn00011010', 'sts MACL,R{n}', 'sys'),
    ('0000nnnn00101010', 'sts PR,R{n}', 'sys'),
    ('11000111dddddddd', 'mova @({d4},PC),R0', 'mem'),
    ('0010nnnnmmmm0000', 'mov.b R{m},@R{n}', 'mem'),
    ('0010nnnnmmmm0001', 'mov.w R{m},@R{n}', 'mem'),
    ('0010nnnnmmmm0010', 'mov.l R{m},@R{n}', 'mem'),
    ('0110nnnnmmmm0000', 'mov.b @R{m},R{n}', 'mem'),
    ('0110nnnnmmmm0001', 'mov.w @R{m},R{n}', 'mem'),
    ('0110nnnnmmmm0010', 'mov.l @R{m},R{n}', 'mem'),
    ('0010nnnnmmmm0100', 'mov.b R{m},@-R{n}', 'mem'),
    ('0010nnnnmmmm0101', 'mov.w R{m},@-R{n}', 'mem'),
    ('0010nnnnmmmm0110', 'mov.l R{m},@-R{n}', 'mem'),
    ('0110nnnnmmmm0100', 'mov.b @R{m}+,R{n}', 'mem'),
    ('0110nnnnmmmm0101', 'mov.w @R{m}+,R{n}', 'mem'),
    ('0110nnnnmmmm0110', 'mov.l @R{m}+,R{n}', 'mem'),
    ('10000000nnnndddd', 'mov.b R0,@({d},R{n})', 'mem'),
    ('10000001nnnndddd', 'mov.w R0,@({d2},R{n})', 'mem'),
    ('0001nnnnmmmmdddd', 'mov.l R{m},@({d4},R{n})', 'mem'),
    ('10000100mmmmdddd', 'mov.b @({d},R{m}),R0', 'mem'),
    ('10000101mmmmdddd', 'mov.w @({d2},R{m}),R0', 'mem'),
    ('0101nnnnmmmmdddd', 'mov.l @({d4},R{m}),R{n}', 'mem'),
    ('0000nnnnmmmm0100', 'mov.b R{m},@(R0,R{n})', 'mem'),
    ('0000nnnnmmmm0101', 'mov.w R{m},@(R0,R{n})', 'mem'),
    ('0000nnnnmmmm0110', 'mov.l R{m},@(R0,R{n})', 'mem'),
    ('0000nnnnmmmm1100', 'mov.b @(R0,R{m}),R{n}', 'mem'),
    ('0000nnnnmmmm1101', 'mov.w @(R0,R{m}),R{n}', 'mem'),
    ('0000nnnnmmmm1110', 'mov.l @(R0,R{m}),R{n}', 'mem'),
    ('11000000dddddddd', 'mov.b R0,@({d},GBR)', 'mem'),
    ('11000001dddddddd', 'mov.w R0,@({d2},GBR)', 'mem'),
    ('11000010dddddddd', 'mov.l R0,@({d4},GBR)', 'mem'),
    ('11000100dddddddd', 'mov.b @({d},GBR),R0', 'mem'),
    ('11000101dddddddd', 'mov.w @({d2},GBR),R0', 'mem'),
    ('11000110dddddddd', 'mov.l @({d4},GBR),R0', 'mem'),
    ('1001nnnndddddddd', 'mov.w @({d2},PC),R{n}', 'mem'),
    ('1101nnnndddddddd', 'mov.l @({d4},PC),R{n}', 'mem'),
    ('11001101iiiiiiii', 'and.b #{i},@(R0,GBR)', 'mem'),
    ('11001111iiiiiiii', 'or.b #{i},@(R0,GBR)', 'mem'),
    ('11001100iiiiiiii', 'tst.b #{i},@(R0,GBR)', 'mem'),
    ('11001110iiiiiiii', 'xor.b #{i},@(R0,GBR)', 'mem'),
    ('0100nnnn00011011', 'tas.b @R{n}', 'mem'),
    ('0000nnnnmmmm1111', 'mac.l @R{m}+,@R{n}+', 'mem'),
    ('0100nnnnmmmm1111', 'mac.w @R{m}+,@R{n}+', 'mem'),
    ('0100mmmm00000111', 'ldc.l @R{m}+,SR', 'mem'),
    ('0100mmmm00010111', 'ldc.l @R{m}+,GBR', 'mem'),
    ('0100mmmm00100111', 'ldc.l @R{m}+,VBR', 'mem'),
    ('0100mmmm00000110', 'lds.l @R{m}+,MACH', 'mem'),
    ('0100mmmm00010110', 'lds.l @R{m}+,MACL', 'mem'),
    ('0100mmmm00100110', 'lds.l @R{m}+,PR', 'mem'),
    ('0100nnnn00000011', 'stc.l SR,@-R{n}', 'mem'),
    ('0100nnnn00010011', 'stc.l GBR,@-R{n}', 'mem'),
    ('0100nnnn00100011', 'stc.l VBR,@-R{n}', 'mem'),
    ('0100nnnn00000010', 'sts.l MACH,@-R{n}', 'mem'),
    ('0100nnnn00010010', 'sts.l MACL,@-R{n}', 'mem'),
    ('0100nnnn00100010', 'sts.l PR,@-R{n}', 'mem'),
    ('10001011dddddddd', 'bf {b8}', 'br'),
    ('10001111dddddddd', 'bf/s {b8}', 'br'),
    ('10001001dddddddd', 'bt {b8}', 'br'),
    ('10001101dddddddd', 'bt/s {b8}', 'br'),
    ('1010dddddddddddd', 'bra {b12}', 'br'),
    ('0000mmmm00100011', 'braf R{m}', 'br'),
    ('1011dddddddddddd', 'bsr {b12}', 'br'),
    ('0000mmmm00000011', 'bsrf R{m}', 'br'),
    ('0100mmmm00101011', 'jmp @R{m}', 'br'),
    ('0100mmmm00001011', 'jsr @R{m}', 'br'),
    ('0000000000001011', 'rts', 'br'),
    ('0000000000101011', 'rte', 'br'),
    ('11000011iiiiiiii', 'trapa #{i}', 'br'),
    ('0000000000011011', 'sleep', 'none'),
]


class Ins:
    def __init__(self, pattern, text, kind):
        self.pattern, self.text, self.kind = pattern, text, kind
        self.name = text.split()[0]
        self.value = int(''.join(c if c in '01' else '0' for c in pattern), 2)
        self.mask = int(''.join('1' if c in '01' else '0' for c in pattern), 2)
        self.fields = {}
        for f in 'nmdi':
            if f in pattern:
                lo = 15 - pattern.rindex(f)
                self.fields[f] = (lo, pattern.count(f))

    def enc(self, **kw):
        w = self.value
        for f, v in kw.items():
            lo, bits = self.fields[f]
            w |= (v & ((1 << bits) - 1)) << lo
        return w

    def dec(self, w):
        return {f: (w >> lo) & ((1 << bits) - 1) for f, (lo, bits) in self.fields.items()}


INS = [Ins(*t) for t in TABLE]
BY_NAME = {}
for _i in INS:
    BY_NAME.setdefault(_i.text, _i)
# The delayed branches: the instruction after them is their delay slot
DELAYED = {'bf/s', 'bt/s', 'bra', 'braf', 'bsr', 'bsrf', 'jmp', 'jsr', 'rts', 'rte'}


def I(text):
    """The table entry with this assembly text, e.g. I('mov.l R{m},@R{n}')"""
    return BY_NAME[text]


def find(w):
    for ins in INS:
        if (w & ins.mask) == ins.value:
            return ins
    return None


def disasm(w, addr=None):
    ins = find(w)
    if ins is None:
        return f'.word 0x{w:04X}'
    f = ins.dec(w)
    d, i = f.get('d', 0), f.get('i', 0)
    v = dict(n=f.get('n'), m=f.get('m'), d=d, d2=d * 2, d4=d * 4, i=f'0x{i:02X}', s=i - 256 if i & 0x80 else i)
    if addr is not None:
        if 'b8' in ins.text:
            v['b8'] = f'0x{(addr + 4 + 2 * (d - 256 if d & 0x80 else d)) & 0xFFFFFFFF:08X}'
        if 'b12' in ins.text:
            v['b12'] = f'0x{(addr + 4 + 2 * (d - 4096 if d & 0x800 else d)) & 0xFFFFFFFF:08X}'
    else:
        v['b8'] = v['b12'] = f'disp {d}'
    text = ins.text.format(**v)
    if addr is not None and '(' in text and ',PC)' in text:
        text += f'   ; 0x{(((addr + 4) & ~3) + d * 4 if "d4" in ins.text else addr + 4 + d * 2) & 0xFFFFFFFF:08X}'
    return text
