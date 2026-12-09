# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
# The VDP2 check: a state (state.h) in Python: registers by name, VRAM, colour RAM, VDP1's framebuffer.
import struct
import numpy as np

NREG = 0x90
NLINES = 270
MAGIC = 0x31533256
PAL, ODD, LINES = 1, 2, 4
SIZE = 16 + NREG * 2 + 0x80000 + 0x1000 + 0x40000
LINES_SIZE = NLINES * NREG * 2 + NLINES * 8

_names = '''TVMD EXTEN TVSTAT VRSIZE HCNT VCNT RSV0C RAMCTL CYCA0L CYCA0U CYCA1L CYCA1U CYCB0L CYCB0U CYCB1L CYCB1U
BGON MZCTL SFSEL SFCODE CHCTLA CHCTLB BMPNA BMPNB PNCN0 PNCN1 PNCN2 PNCN3 PNCR PLSZ MPOFN MPOFR
MPABN0 MPCDN0 MPABN1 MPCDN1 MPABN2 MPCDN2 MPABN3 MPCDN3 MPABRA MPCDRA MPEFRA MPGHRA MPIJRA MPKLRA MPMNRA MPOPRA
MPABRB MPCDRB MPEFRB MPGHRB MPIJRB MPKLRB MPMNRB MPOPRB SCXIN0 SCXDN0 SCYIN0 SCYDN0 ZMXIN0 ZMXDN0 ZMYIN0 ZMYDN0
SCXIN1 SCXDN1 SCYIN1 SCYDN1 ZMXIN1 ZMXDN1 ZMYIN1 ZMYDN1 SCXN2 SCYN2 SCXN3 SCYN3 ZMCTL SCRCTL VCSTAU VCSTAL
LSTA0U LSTA0L LSTA1U LSTA1L LCTAU LCTAL BKTAU BKTAL RPMD RPRCTL KTCTL KTAOF OVPNRA OVPNRB RPTAU RPTAL
WPSX0 WPSY0 WPEX0 WPEY0 WPSX1 WPSY1 WPEX1 WPEY1 WCTLA WCTLB WCTLC WCTLD LWTA0U LWTA0L LWTA1U LWTA1L
SPCTL SDCTL CRAOFA CRAOFB LNCLEN SFPRMD CCCTL SFCCMD PRISA PRISB PRISC PRISD PRINA PRINB PRIR RSVFE
CCRSA CCRSB CCRSC CCRSD CCRNA CCRNB CCRR CCRLB CLOFEN CLOFSL COAR COAG COAB COBR COBG COBB'''.split()
assert len(_names) == NREG
REG = {n: i for i, n in enumerate(_names)}
NAME = _names


class State:
    def __init__(self, data=None):
        if data is None:
            self.flags = 0
            self.tvmr = self.fbcr = 0
            self.regs = np.zeros(NREG, '<u2')
            self.vram = np.zeros(0x80000, 'u1')
            self.cram = np.zeros(0x1000, 'u1')
            self.fb = np.zeros(0x40000, 'u1')
            self.lines = None
            self.cells = None
            return
        magic, self.flags, self.tvmr, self.fbcr = struct.unpack_from('<IIHH', data, 0)
        assert magic == MAGIC, 'not a state'
        o = 16
        self.regs = np.frombuffer(data, '<u2', NREG, o).copy(); o += NREG * 2
        self.vram = np.frombuffer(data, 'u1', 0x80000, o).copy(); o += 0x80000
        self.cram = np.frombuffer(data, 'u1', 0x1000, o).copy(); o += 0x1000
        self.fb = np.frombuffer(data, 'u1', 0x40000, o).copy(); o += 0x40000
        self.lines = self.cells = None
        if self.flags & LINES and len(data) >= o + LINES_SIZE:
            self.lines = np.frombuffer(data, '<u2', NLINES * NREG, o).reshape(NLINES, NREG).copy(); o += NLINES * NREG * 2
            self.cells = np.frombuffer(data, '<u4', NLINES * 2, o).reshape(NLINES, 2).copy()

    @staticmethod
    def load(path):
        return State(open(path, 'rb').read())

    def copy(self):
        s = State()
        s.flags, s.tvmr, s.fbcr = self.flags, self.tvmr, self.fbcr
        s.regs, s.vram, s.cram, s.fb = self.regs.copy(), self.vram.copy(), self.cram.copy(), self.fb.copy()
        if self.lines is not None:
            s.lines, s.cells = self.lines.copy(), self.cells.copy()
        return s

    def flat(self):
        """The same state drawn from the frame's registers alone."""
        s = self.copy()
        s.lines = s.cells = None
        s.flags &= ~LINES
        return s

    def tobytes(self):
        flags = self.flags | LINES if self.lines is not None else self.flags & ~LINES
        b = struct.pack('<IIHHHH', MAGIC, flags, self.tvmr, self.fbcr, 0, 0)
        b += self.regs.astype('<u2').tobytes() + self.vram.tobytes() + self.cram.tobytes() + self.fb.tobytes()
        if self.lines is not None:
            b += self.lines.astype('<u2').tobytes() + self.cells.astype('<u4').tobytes()
        return b

    def save(self, path):
        with open(path, 'wb') as f:
            f.write(self.tobytes())

    def __getitem__(self, name):
        return int(self.regs[REG[name]])

    def __setitem__(self, name, v):
        self.regs[REG[name]] = v & 0xFFFF

    def vw(self, addr):
        """VRAM word at a byte address."""
        addr &= 0x7FFFE
        return int(self.vram[addr]) << 8 | int(self.vram[addr + 1])

    def set_vw(self, addr, v):
        addr &= 0x7FFFE
        self.vram[addr] = v >> 8 & 0xFF
        self.vram[addr + 1] = v & 0xFF

    def cw(self, addr):
        addr &= 0xFFE
        return int(self.cram[addr]) << 8 | int(self.cram[addr + 1])

    def set_cw(self, addr, v):
        addr &= 0xFFE
        self.cram[addr] = v >> 8 & 0xFF
        self.cram[addr + 1] = v & 0xFF

    def fbw(self, x, y):
        """A 16-bit framebuffer pixel."""
        a = ((y & 0xFF) * 512 + (x & 0x1FF)) * 2
        return int(self.fb[a]) << 8 | int(self.fb[a + 1])

    def varying(self):
        """Registers that change inside the display, with the lines where they do."""
        if self.lines is None:
            return {}
        n = 224 if not self['TVMD'] & 0x30 else 240 if (self['TVMD'] & 0x30) == 0x10 else 256
        out = {}
        for i in range(NREG):
            if NAME[i] in ('TVSTAT', 'HCNT', 'VCNT'):
                continue
            col = self.lines[:n, i]
            ch = np.nonzero(col[1:] != col[:-1])[0] + 1
            if len(ch):
                out[NAME[i]] = ch.tolist()
        return out

    def dump(self):
        return ' '.join(f'{NAME[i]}={int(self.regs[i]):04X}' for i in range(NREG) if self.regs[i])


def read_pic(path):
    b = open(path, 'rb').read()
    magic, w, h, bits = struct.unpack_from('<4I', b, 0)
    assert magic == 0x314F3256, 'not a picture'
    return np.frombuffer(b, '<u4', w * h, 16).reshape(h, w), bits
