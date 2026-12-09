#!/usr/bin/env python3
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
"""The VDP1 check: Yabanjin's VDP1 against Mednafen's and Ymir's, command list by command list.

  vdp1check.py check [DIGESTS]          the states (made once into $CHECKS_OUT/vdp1/states), drawn
                                        by Yabanjin and compared with the references' digests
  vdp1check.py digest DIGESTS           the references' digests of the states, written to DIGESTS
  vdp1check.py gen CLASS N DIR [SEED]   N random states of a class into DIR (CLASS: see CLASSES)
  vdp1check.py cmp DIR [RUNNER...]      run the runners over DIR's states and compare the
                                        framebuffers they leave (default: yab mdfn ymir)
  vdp1check.py show STATE [RUNNER...]   one state's framebuffers as PNGs beside it
  vdp1check.py list STATE               a state's command list as text

A state (state.h's v1s) is the VDP1's registers, its VRAM and the draw framebuffer before the
list; a runner ($CHECKS_OUT/vdp1/yab, mdfn or ymir, made by build.sh) writes the framebuffer after
the list. Words are compared as on the bus. A digest is the first 8 hex digits of the SHA-1 of a
framebuffer after the list.
"""
import gzip, hashlib, os, random, struct, subprocess, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.environ.get('CHECKS_OUT', os.path.join(HERE, '..', 'out')), 'vdp1')
STATES = os.path.join(OUT, 'states')
DIGESTS = os.path.join(HERE, 'digests', 'states-5-1.txt.gz')
MAGIC_S, MAGIC_O = 0x32533156, 0x314F3156
HDR = 32   # a state's header (state.h)

# ---------------------------------------------------------------- a state

class State:
    def __init__(self, rnd):
        self.r = rnd
        self.tvmr = 0; self.fbcr = 0; self.ptmr = 1; self.ewdr = 0; self.ewlr = 0; self.ewrr = 0
        self.vram = bytearray(0x80000)
        self.fb = bytearray(0x40000)
        self.ncmd = 0

    def w16(self, addr, v):
        self.vram[addr & 0x7FFFF] = (v >> 8) & 0xFF
        self.vram[(addr + 1) & 0x7FFFF] = v & 0xFF

    def cmd(self, ctrl, link=0, pmod=0, colr=0, srca=0, size=0, pts=(0,) * 8, grda=0, at=None):
        a = (self.ncmd if at is None else at) * 0x20
        if at is None:
            self.ncmd += 1
        for i, v in enumerate([ctrl, link, pmod, colr, srca, size] + [p & 0xFFFF for p in pts] + [grda, 0]):
            self.w16(a + i * 2, v)
        return a

    def end(self):
        return self.cmd(0x8000)

    def sysclip(self, x=319, y=223):
        return self.cmd(0x0009, pts=(0, 0, 0, 0, x, y, 0, 0))

    def userclip(self, x0, y0, x1, y1):
        return self.cmd(0x0008, pts=(x0, y0, 0, 0, x1, y1, 0, 0))

    def local(self, x, y):
        return self.cmd(0x000A, pts=(x, y, 0, 0, 0, 0, 0, 0))

    def bytes(self):
        return struct.pack('<I6H2h6H', MAGIC_S, self.tvmr, self.fbcr, self.ptmr, self.ewdr, self.ewlr, self.ewrr, 0, 0, 0, 0, 0, 0, 0, 0) + bytes(self.vram) + bytes(self.fb)

    # Texture and table data, as 16-bit words: colours with the top bit set, the values that
    # mean something (0 transparent; the end codes 0x7FFF, 0xFF and 0xF), palette-like words
    # below 0x4000. Words from 0x4000 to 0x7FFE are left out unless asked for (mid=True):
    # Mednafen takes them all as end codes in the RGB mode, Ymir and MiSTer only 0x7FFF.
    def fill_data(self, lo=0x8000, hi=0x80000, mid=False, ec16=True):
        r = self.r
        data = bytearray(hi - lo)
        sparse = r.randrange(3) == 0
        for p in range(0, hi - lo, 2):
            k = r.randrange(100)
            if k < (35 if sparse else 62):
                v = 0x8000 | r.getrandbits(15)
            elif k < (75 if sparse else 74):
                v = 0
            elif k < 84:
                v = r.getrandbits(14)
            elif k < 88:
                v = 0x7FFF if ec16 else 0xFFFF
            elif k < 92:
                v = r.choice((0xFFFF, 0xFF00 | r.getrandbits(8), r.getrandbits(8) << 8 | 0xFF, 0x8F0F | r.getrandbits(4) << 4, 0xF0F0))
            elif k < 96:
                v = r.choice((0x0000, 0x00FF, 0xFF00, 0x000F, 0xF000, 0x8000, 0x0F00, 0x00F0)) | (r.getrandbits(15) & r.getrandbits(15) & 0x8F0F)
            else:
                v = (0x4000 | r.getrandbits(14)) if mid else (0x8000 | r.getrandbits(15))
            if not mid and 0x4000 <= v <= 0x7FFF and not (ec16 and v == 0x7FFF):
                v |= 0x8000
            data[p] = v >> 8; data[p + 1] = v & 0xFF
        self.vram[lo:hi] = data

    def fill_fb(self, kind=None):
        r = self.r
        kind = r.randrange(4) if kind is None else kind
        if kind == 0:
            return
        if kind == 1:
            v = r.getrandbits(16)
            self.fb[:] = bytes((v >> 8, v & 0xFF)) * 0x20000
        else:
            b = bytearray(r.getrandbits(8) for _ in range(0x40000))
            if kind == 3:
                for i in range(0, 0x40000, 2):
                    b[i] |= 0x80
            self.fb[:] = b


def pmod(r, colour=None, calc=None, **bits):
    """CMDPMOD from named bits: mon hss pclp clip cmod mesh ecd spd"""
    v = ((r.randrange(8) if colour is None else colour) << 3) | (r.randrange(8) if calc is None else calc)
    for name, bit in (('mon', 15), ('hss', 12), ('pclp', 11), ('clip', 10), ('cmod', 9), ('mesh', 8), ('ecd', 7), ('spd', 6)):
        if bits.get(name):
            v |= 1 << bit
    return v


def rbit(r, p):
    return 1 if r.random() < p else 0


def coord(r, lo=-40, hi=360):
    return r.randrange(lo, hi)


def start_list(s, r, clip=True):
    """System clip, user clip and local coordinates: the usual head of a list"""
    s.sysclip(319, 223)
    if clip:
        x0, y0 = r.randrange(0, 200), r.randrange(0, 150)
        s.userclip(x0, y0, x0 + r.randrange(1, 200), y0 + r.randrange(1, 120))
    s.local(r.choice((0, 0, 0, r.randrange(-50, 200))), r.choice((0, 0, 0, r.randrange(-50, 150))))


def sprite_src(s, r, colour, opt={}):
    w = r.randrange(1, 9) * 8
    h = r.randrange(1, 33)
    # zero: a texture 0 texels wide half the time, and 0 lines high now and then (CMDSIZE allows both)
    if opt.get('zero'):
        w = 0 if r.random() < 0.5 else w
        h = 0 if r.random() < 0.15 else h
    # on a 32-byte boundary unless let loose (the low bits are not all used in every mode)
    srca = r.randrange(0x8000 // 8, 0x70000 // 8)
    if not opt.get('srca'):
        srca &= ~3
    return srca, (w // 8) << 8 | h, w, h


BITS = ('mon', 'hss', 'pclp', 'clip', 'cmod', 'mesh', 'ecd', 'spd')


def bits(r, opt):
    """The mode bits a class lets loose; end codes are off (ECD set) unless it names them"""
    b = {k: rbit(r, opt.get(k, 0)) for k in BITS}
    if 'ecd' not in opt:
        b['ecd'] = 1
    return b


# ---------------------------------------------------------------- the classes

def gen_ns(s, r, opt):
    """Normal sprites; opt names the bits let loose"""
    s.fill_data(mid=opt.get('mid', False), ec16='ecd' in opt); s.fill_fb(opt.get('fb'))
    start_list(s, r, clip=opt.get('clipcmd', True))
    for _ in range(opt.get('n', 12)):
        colour = opt['colour'] if 'colour' in opt else r.randrange(8)
        calc = opt['calc'] if 'calc' in opt else r.randrange(8)
        srca, size, w, h = sprite_src(s, r, colour, opt)
        pm = pmod(r, colour, calc, **bits(r, opt))
        ctrl = 0x0000 | (r.randrange(4) << 4 if opt.get('flip') else 0)
        # inside the system clip unless the class is about its edges
        x, y = (coord(r, -70, 330), coord(r, -40, 230)) if opt.get('edge') else (r.randrange(0, 320 - w), r.randrange(0, 224 - h))
        if opt.get('big'):      # the bits above a coordinate's own: 11 bits and a sign are used
            x = (x & 0x7FF) | (r.getrandbits(5) << 11)
            y = (y & 0x7FF) | (r.getrandbits(5) << 11)
        colr = r.getrandbits(16)
        if colour == 1 and not opt.get('lut'):
            colr &= ~3          # a lookup table on its 32-byte boundary (Ymir takes the low bits too)
        s.cmd(ctrl, 0, pm, colr, srca, size, (x, y, 0, 0, 0, 0, 0, 0), r.randrange(0x70000 // 8, 0x7F000 // 8))
    s.end()


def gen_ss(s, r, opt):
    """Scaled sprites: by two corners (zoom point 0) or a zoom point and a size"""
    s.fill_data(mid=opt.get('mid', False), ec16='ecd' in opt); s.fill_fb(opt.get('fb'))
    if opt.get('solid'):      # every dot one opaque colour: what is covered, whatever the sampling
        s.vram[0x8000:] = b'\xff' * 0x78000
    start_list(s, r, clip=opt.get('clipcmd', True))
    for _ in range(opt.get('n', 10)):
        colour = opt['colour'] if 'colour' in opt else r.randrange(8)
        calc = opt['calc'] if 'calc' in opt else r.randrange(8)
        srca, size, w, h = sprite_src(s, r, colour, opt)
        pm = pmod(r, colour, calc, **bits(r, opt))
        zp = opt['zp'] if 'zp' in opt else r.choice((0, 0, 5, 6, 7, 9, 10, 11, 13, 14, 15, r.randrange(16)))
        ctrl = 0x0001 | (zp << 8) | (r.randrange(4) << 4 if opt.get('flip') else 0)
        x, y = (coord(r, -30, 330), coord(r, -20, 230)) if opt.get('edge') else (r.randrange(90, 230), r.randrange(70, 150))
        if opt.get('neg'):
            xb, yb = r.randrange(-40, 80), r.randrange(-40, 60)
        else:
            xb, yb = r.randrange(0, 80), r.randrange(0, 60)
        xc, yc = (x + xb, y + yb) if zp == 0 or opt.get('abs') else (coord(r, -30, 330), coord(r, -20, 230))
        if zp == 0:      # two corners: B is not used
            xb, yb = r.getrandbits(8), r.getrandbits(8)
        colr = r.getrandbits(16)
        if colour == 1 and not opt.get('lut'):
            colr &= ~3
        s.cmd(ctrl, 0, pm, colr, srca, size, (x, y, xb, yb, xc, yc, 0, 0), r.randrange(0x70000 // 8, 0x7F000 // 8))
    s.end()


def quad(r, opt):
    kind = opt.get('quad', r.randrange(4))
    x, y = (coord(r, -20, 300), coord(r, -20, 200)) if opt.get('edge') else (r.randrange(10, 240), r.randrange(10, 160))
    w, h = r.randrange(0, 70), r.randrange(0, 50)
    if kind == 0:     # an upright rectangle
        return (x, y, x + w, y, x + w, y + h, x, y + h)
    if kind == 1:     # a rectangle with its corners in another order
        p = [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]
        k = r.randrange(4)
        p = p[k:] + p[:k]
        if r.randrange(2):
            p.reverse()
        return sum(p, ())
    if kind == 2:     # near a rectangle
        j = lambda: r.randrange(-6, 7)
        return (x + j(), y + j(), x + w + j(), y + j(), x + w + j(), y + h + j(), x + j(), y + h + j())
    if opt.get('edge'):
        return tuple(coord(r, -40, 360) if i % 2 == 0 else coord(r, -40, 260) for i in range(8))
    return tuple(r.randrange(5, 315) if i % 2 == 0 else r.randrange(5, 219) for i in range(8))


def gen_quad(comm):
    def g(s, r, opt):
        s.fill_data(mid=opt.get('mid', False), ec16='ecd' in opt); s.fill_fb(opt.get('fb'))
        start_list(s, r, clip=opt.get('clipcmd', True))
        for _ in range(opt.get('n', 8)):
            colour = opt['colour'] if 'colour' in opt else r.randrange(8)
            calc = opt['calc'] if 'calc' in opt else r.randrange(8)
            srca, size, w, h = sprite_src(s, r, colour, opt)
            b = bits(r, opt)
            c = comm if comm is not None else r.choice((2, 4, 5, 6))
            # Shapes without a texture: SPD and ECD set, as the manual asks, unless let loose
            # (Mednafen takes their transparency from a texel left by the last sprite; Ymir and
            # MiSTer draw them whatever the bits)
            if c != 2 and not opt.get('rawbits'):
                b['spd'] = b['ecd'] = 1
            pm = pmod(r, colour, calc, **b)
            ctrl = c | (r.randrange(4) << 4 if opt.get('flip') else 0)
            colr = r.getrandbits(16) if c == 2 else (0x8000 | r.getrandbits(15) if not opt.get('anycolr') else r.getrandbits(16))
            if c == 2 and colour == 1 and not opt.get('lut'):
                colr &= ~3
            s.cmd(ctrl, 0, pm, colr, srca, size, quad(r, opt), r.randrange(0x70000 // 8, 0x7F000 // 8))
        s.end()
    return g


def gen_list(s, r, opt):
    """The list's own logic: jumps, calls, returns, skips, the end bit, unused command numbers"""
    s.fill_data(); s.fill_fb(0)
    n = 40
    s.ncmd = 0
    order = list(range(n))
    for i in range(n):
        jp = r.choice((0, 0, 0, 1, 2, 3, 4, 5, 6, 7)) if opt.get('jump', True) else 0
        comm = r.choice((0, 0, 0, 0, 8, 9, 10, 4, 6)) if not opt.get('odd') else r.choice((0, 0, 3, 7, 11, 12, 13, 14, 15, 0x10, 0x20, 0x40, 0x80))
        ctrl = (jp << 12) | comm
        if i == 0:
            ctrl = 0x0009; 
        link = (r.randrange(n + 4) * 0x20) >> 3 if not opt.get('oddlink') else r.getrandbits(16) & 0x3FF
        x, y = r.randrange(0, 300), r.randrange(0, 200)
        if comm == 9:
            pts = (0, 0, 0, 0, r.choice((319, 319, r.randrange(1, 400))), r.choice((223, 223, r.randrange(1, 300))), 0, 0)
        elif comm in (8, 11):
            pts = (r.randrange(0, 200), r.randrange(0, 150), 0, 0, r.randrange(0, 320), r.randrange(0, 224), 0, 0)
        elif comm == 10:
            pts = (r.randrange(-30, 60), r.randrange(-30, 60), 0, 0, 0, 0, 0, 0)
        elif comm in (4, 6, 7, 5):
            pts = (x, y, x + 9, y, x + 9, y + 9, x, y + 9)
        else:
            pts = (x, y, x + 12, y + 12, x + 16, y + 16, x, y + 12)
        if i == 0:
            pts = (0, 0, 0, 0, 319, 223, 0, 0)
        s.cmd(ctrl, link, pmod(r, 5, 0, clip=rbit(r, 0.3), cmod=rbit(r, 0.3), spd=1, ecd=1), 0x8000 | r.getrandbits(15), 0x8000 // 8 + i * 16, (1 << 8) | 8, pts, 0)
    for i in range(n, n + 4):
        s.cmd(0x8000 if r.randrange(4) else 0x0000, at=i)
    s.ncmd = n + 4
    s.end()
    # sprites of one plain colour each, so that what was drawn is seen
    for i in range(n):
        a = 0x8000 + i * 128
        c = 0x8000 | ((i * 37) & 0x7FFF) | 0x0421
        for k in range(64):
            s.w16(a + k * 2, c)


CLASSES = {
    # Normal sprites, one thing at a time. The plain ones: inside the screen, RGB, no end codes,
    # replace, an empty framebuffer.
    'ns-plain':   (gen_ns, dict(colour=5, calc=0, fb=0)),
    'ns-srca':    (gen_ns, dict(calc=0, fb=0, srca=1)),
    'ns-srca5':   (gen_ns, dict(colour=5, calc=0, fb=0, srca=1)),
    'ns-srca4':   (gen_ns, dict(colour=4, calc=0, fb=0, srca=1)),
    'ns-srca0':   (gen_ns, dict(colour=0, calc=0, fb=0, srca=1)),
    'ns-8bpp':    (gen_ns, dict(colour=4, calc=0, fb=0, tvmr=1)),
    'ns-hdtv':    (gen_ns, dict(colour=5, calc=0, fb=0, tvmr=4)),
    'ns-rot':     (gen_ns, dict(colour=5, calc=0, fb=0, tvmr=2)),
    'ns-rot8':    (gen_ns, dict(colour=4, calc=0, fb=0, tvmr=3)),
    'ns-die':     (gen_ns, dict(colour=5, calc=0, fb=0, fbcr=8)),
    'ns-dil':     (gen_ns, dict(colour=5, calc=0, fb=0, fbcr=12)),
    'pg-die':     (gen_quad(4), dict(colour=5, calc=0, fb=0, quad=2, fbcr=8)),
    'pg-8bpp':    (gen_quad(4), dict(colour=5, calc=0, fb=0, quad=2, tvmr=1)),
    'ns-big':     (gen_ns, dict(colour=5, calc=0, fb=0, big=1)),
    'ss-solid0':  (gen_ss, dict(colour=5, calc=0, fb=0, solid=1, zp=0, n=4)),
    'ss-solid':   (gen_ss, dict(colour=5, calc=0, fb=0, solid=1, n=4)),
    'ss-solidneg': (gen_ss, dict(colour=5, calc=0, fb=0, solid=1, neg=1, n=4)),
    'ss-cov':     (gen_ss, dict(colour=5, calc=0, fb=0, spd=1)),
    'ss-cov0':    (gen_ss, dict(colour=5, calc=0, fb=0, spd=1, zp=0)),
    'ss-covneg':  (gen_ss, dict(colour=5, calc=0, fb=0, spd=1, neg=1)),
    'ds-cov':     (gen_quad(2), dict(colour=5, calc=0, fb=0, spd=1)),
    'ns-lut':     (gen_ns, dict(colour=1, calc=0, fb=0, lut=1)),
    'ns-colour':  (gen_ns, dict(calc=0, fb=0)),
    'ns-flip':    (gen_ns, dict(colour=5, calc=0, fb=0, flip=1)),
    'ns-spd':     (gen_ns, dict(calc=0, fb=0, spd=0.5)),
    'ns-ecd':     (gen_ns, dict(calc=0, fb=0, ecd=0.3, spd=0.3)),
    'ns-ecdflip': (gen_ns, dict(calc=0, fb=0, ecd=0.3, spd=0.3, flip=1)),
    'ns-mid':     (gen_ns, dict(colour=5, calc=0, fb=0, mid=1, ecd=0.5)),
    'ns-edge':    (gen_ns, dict(colour=5, calc=0, fb=0, edge=1)),
    'ns-edgeecd': (gen_ns, dict(colour=5, calc=0, fb=0, edge=1, ecd=0.2)),
    'ns-clip':    (gen_ns, dict(colour=5, calc=0, fb=0, clip=0.7, cmod=0.5)),
    'ns-pclp':    (gen_ns, dict(colour=5, calc=0, fb=0, pclp=0.5, clip=0.5, cmod=0.5, edge=1)),
    'ns-mesh':    (gen_ns, dict(colour=5, calc=0, fb=0, mesh=0.6)),
    'ns-hss':     (gen_ns, dict(calc=0, fb=0, hss=0.6)),
    'ns-calc':    (gen_ns, dict(colour=5, fb=3)),
    'ns-calcfb':  (gen_ns, dict(colour=5, fb=2)),
    'ns-calcpal': (gen_ns, dict(fb=2)),
    'ns-mon':     (gen_ns, dict(calc=0, fb=2, mon=0.6)),
    'ns-zero':    (gen_ns, dict(calc=0, fb=0, flip=1, spd=0.5, zero=1, n=24)),
    'ds-zero':    (gen_quad(2), dict(fb=0, flip=1, spd=0.5, zero=1, n=24)),
    'ns-all':     (gen_ns, dict(flip=1, spd=0.3, ecd=0.5, clip=0.4, cmod=0.4, pclp=0.3, mesh=0.3, hss=0.2, mon=0.15, edge=1, srca=1)),
    # scaled sprites
    'ss-two':     (gen_ss, dict(colour=5, calc=0, fb=0, zp=0)),
    'ss-zoom':    (gen_ss, dict(colour=5, calc=0, fb=0)),
    'ss-neg':     (gen_ss, dict(colour=5, calc=0, fb=0, neg=1)),
    'ss-ecd':     (gen_ss, dict(calc=0, fb=0, ecd=0.3, spd=0.3)),
    'ss-hss':     (gen_ss, dict(calc=0, fb=0, hss=0.6)),
    'ss-all':     (gen_ss, dict(flip=1, spd=0.3, ecd=0.5, clip=0.4, cmod=0.4, pclp=0.3, mesh=0.3, hss=0.2, mon=0.15, neg=1, edge=1)),
    # the four-point primitives: upright rectangles first (no slopes to argue about)
    'ds-rect':    (gen_quad(2), dict(colour=5, calc=0, fb=0, quad=0)),
    'ds-turn':    (gen_quad(2), dict(colour=5, calc=0, fb=0, quad=1)),
    'ds-any':     (gen_quad(2), dict(colour=5, calc=0, fb=0)),
    'pg-rect':    (gen_quad(4), dict(colour=5, calc=0, fb=0, quad=0)),
    'pg-any':     (gen_quad(4), dict(colour=5, calc=0, fb=0)),
    'pg-turn':    (gen_quad(4), dict(colour=5, calc=0, fb=0, quad=1)),
    'pg-near':    (gen_quad(4), dict(colour=5, calc=0, fb=0, quad=2)),
    'pg-rand':    (gen_quad(4), dict(colour=5, calc=0, fb=0, quad=3)),
    'ds-near':    (gen_quad(2), dict(colour=5, calc=0, fb=0, quad=2)),
    'pl-near':    (gen_quad(5), dict(colour=5, calc=0, fb=0, quad=2)),
    'pg-raw':     (gen_quad(4), dict(colour=5, calc=0, fb=0, quad=0, rawbits=1, spd=0.3, ecd=0.5)),
    'pg-calc':    (gen_quad(4), dict(fb=3, quad=0, anycolr=1)),
    'pl-rect':    (gen_quad(5), dict(colour=5, calc=0, fb=0, quad=0)),
    'pl-any':     (gen_quad(5), dict(colour=5, calc=0, fb=0)),
    'ln-any':     (gen_quad(6), dict(colour=5, calc=0, fb=0)),
    'quad-all':   (gen_quad(None), dict(flip=1, spd=0.3, ecd=0.5, clip=0.4, cmod=0.4, pclp=0.3, mesh=0.3, hss=0.2, mon=0.15, anycolr=1, edge=1)),
    # Gouraud shading on the four-point primitives (what games shade): lookup-table and RGB texels,
    # polygons, then half luminance and half transparency on top
    'ds-g1':      (gen_quad(2), dict(colour=1, calc=4, fb=0)),
    'ds-g1rect':  (gen_quad(2), dict(colour=1, calc=4, fb=0, quad=0)),
    'ds-g1near':  (gen_quad(2), dict(colour=1, calc=4, fb=0, quad=2)),
    'ds-g5':      (gen_quad(2), dict(colour=5, calc=4, fb=0)),
    'pg-g':       (gen_quad(4), dict(colour=5, calc=4, fb=0)),
    'pg-grect':   (gen_quad(4), dict(colour=5, calc=4, fb=0, quad=0)),
    'ds-g6':      (gen_quad(2), dict(colour=5, calc=6, fb=3)),
    'ds-g7':      (gen_quad(2), dict(colour=5, calc=7, fb=3)),
    'ln-g':       (gen_quad(6), dict(colour=5, calc=4, fb=0)),
    'pl-g':       (gen_quad(5), dict(colour=5, calc=4, fb=0)),
    # the list
    'list':       (gen_list, dict()),
    'list-plain': (gen_list, dict(jump=False)),
    'list-odd':   (gen_list, dict(odd=1)),
    'list-link':  (gen_list, dict(oddlink=1)),
}


for _z in range(16):
    CLASSES[f'ss-z{_z:x}'] = (gen_ss, dict(colour=5, calc=0, fb=0, solid=1, zp=_z, n=4))
    CLASSES[f'ss-n{_z:x}'] = (gen_ss, dict(colour=5, calc=0, fb=0, solid=1, zp=_z, n=4, neg=1))
for _c in range(8):
    CLASSES[f'ns-c{_c}'] = (gen_ns, dict(colour=_c, calc=0, fb=0))
    CLASSES[f'ns-k{_c}'] = (gen_ns, dict(colour=5, calc=_c, fb=3))
    CLASSES[f'ns-p{_c}'] = (gen_ns, dict(colour=4, calc=_c, fb=2))
    CLASSES[f'ns-e{_c}'] = (gen_ns, dict(colour=_c, calc=0, fb=0, ecd=0.2))
    CLASSES[f'ns-s{_c}'] = (gen_ns, dict(colour=_c, calc=0, fb=1, spd=0.7))
    CLASSES[f'ns-h{_c}'] = (gen_ns, dict(colour=_c, calc=0, fb=0, hss=0.7))
    CLASSES[f'ns-m{_c}'] = (gen_ns, dict(colour=_c, calc=0, fb=2, mon=0.7))
# high speed shrink on scaled and distorted sprites, RGB texels: even texels, odd ones (FBCR's EOS)
CLASSES['ss-h5'] = (gen_ss, dict(colour=5, calc=0, fb=0, hss=1))
CLASSES['ss-h5eos'] = (gen_ss, dict(colour=5, calc=0, fb=0, hss=1, fbcr=0x10))
CLASSES['ss-h5flip'] = (gen_ss, dict(colour=5, calc=0, fb=0, hss=1, flip=1, fbcr=0x10))
CLASSES['ds-h5'] = (gen_quad(2), dict(colour=5, calc=0, fb=0, hss=1, flip=1))
# flipped textures on scaled and distorted sprites
CLASSES['ss-flip'] = (gen_ss, dict(colour=5, calc=0, fb=0, flip=1))
CLASSES['ss-flipneg'] = (gen_ss, dict(colour=5, calc=0, fb=0, flip=1, neg=1))
CLASSES['ds-flip'] = (gen_quad(2), dict(colour=5, calc=0, fb=0, flip=1))


def gen(cls, n, d, seed=1):
    os.makedirs(d, exist_ok=True)
    g, opt = CLASSES[cls]
    for i in range(n):
        r = random.Random(zlib.crc32(f'{cls}/{seed}/{i}'.encode()))
        s = State(r)
        for k in ('tvmr', 'fbcr'):
            if k in opt:
                setattr(s, k, opt[k])
        g(s, r, opt)
        open(f'{d}/{cls}-{i:04d}.v1s', 'wb').write(s.bytes())


# ---------------------------------------------------------------- running and comparing

def run(runner, d, states):
    out = f'{d}/out'
    os.makedirs(out, exist_ok=True)
    for i in range(0, len(states), 200):
        # (the runners' own logs are left out)
        if subprocess.run([f'{OUT}/{runner}', out] + states[i:i + 200], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
            sys.exit(f'{runner} failed on one of {states[i]} .. {states[min(i + 199, len(states) - 1)]}')


def load_o(path):
    b = open(path, 'rb').read()
    magic, edsr, lopr, copr, _ = struct.unpack('<I4H', b[:12])
    assert magic == MAGIC_O, path
    return (edsr, lopr, copr), b[12:]


def diff_words(a, b):
    if a == b:
        return 0
    return sum(1 for i in range(0, len(a), 2) if a[i:i + 2] != b[i:i + 2])


def cmp(d, runners):
    """Per class: how many states every runner draws the same, where the references agree and
    the first runner differs (what to look at), and where the references differ"""
    states = sorted(f'{d}/{f}' for f in os.listdir(d) if f.endswith('.v1s'))
    for rn in runners:
        run(rn, d, states)
    by = {}
    for s in states:
        name = os.path.basename(s)[:-4]
        cls = name.rsplit('-', 1)[0]
        outs = [load_o(f'{d}/out/{name}.{rn}') for rn in runners]
        row = by.setdefault(cls, dict(n=0, same=0, bug=0, bugw=0, worst=(0, ''), refs=0, ym=0, yy=0, copr=0))
        row['n'] += 1
        w = diff_words(outs[0][1], outs[1][1])
        row['copr'] += outs[0][0][2] != outs[1][0][2]
        if len(runners) > 2:
            wr = diff_words(outs[1][1], outs[2][1])
            w2 = diff_words(outs[0][1], outs[2][1])
            if wr:
                row['refs'] += 1
                row['ym'] += w == 0
                row['yy'] += w2 == 0
                continue
        if w == 0:
            row['same'] += 1
        else:
            row['bug'] += 1
            row['bugw'] += w
            if w > row['worst'][0]:
                row['worst'] = (w, name)
    for cls, row in by.items():
        line = f"{cls:12s} {row['n']:4d} states: {row['same']:4d} the same, {row['bug']:4d} differ ({row['bugw']} words; worst {row['worst'][0]} in {row['worst'][1] or '-'})"
        if len(runners) > 2:
            line += f"; references differ in {row['refs']} ({runners[0]} as {runners[1]} {row['ym']}, as {runners[2]} {row['yy']})"
        print(line)


def png(path, w, h, rgb):
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d))
    raw = b''.join(b'\x00' + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def fb_rgb(fb, w=512, h=256):
    out = bytearray()
    for i in range(0, w * h * 2, 2):
        v = fb[i] << 8 | fb[i + 1]
        if v & 0x8000:
            out += bytes(((v & 31) << 3, ((v >> 5) & 31) << 3, ((v >> 10) & 31) << 3))
        else:   # a palette word: grey by its low bits, so that shapes show
            g = (v * 37) & 0xFF if v else 0
            out += bytes((g, g // 2, g))
    return bytes(out)


def show(state, runners):
    d = os.path.dirname(state) or '.'
    name = os.path.basename(state)[:-4]
    for rn in runners:
        run(rn, d, [state])
    fbs = [load_o(f'{d}/out/{name}.{rn}')[1] for rn in runners]
    rows = []
    for fb in fbs:
        rows.append(fb_rgb(fb))
    a, b = fbs[0], fbs[1]
    dm = bytearray()
    n = 0
    for i in range(0, 512 * 256 * 2, 2):
        if a[i:i + 2] != b[i:i + 2]:
            dm += b'\xff\x00\x00'; n += 1
        else:
            dm += b'\x20\x20\x20'
    rows.append(bytes(dm))
    w, h = 512, 256
    img = bytearray()
    for y in range(h):
        for rgb in rows:
            img += rgb[y * w * 3:(y + 1) * w * 3]
    p = f'{d}/out/{name}.png'
    png(p, w * len(rows), h, bytes(img))
    print(p, f'({" | ".join(runners)} | difference: {n} words)')


def listing(state):
    b = open(state, 'rb').read()
    vram = b[HDR:HDR + 0x80000]
    r16 = lambda a: vram[a] << 8 | vram[a + 1]
    s16 = lambda a: (r16(a) ^ 0x8000) - 0x8000
    print('TVMR %04x FBCR %04x; local %d,%d system clip %d,%d user clip %d,%d %d,%d' % (struct.unpack('<2H', b[4:8]) + struct.unpack('<2h6H', b[16:32])))
    addr, ret, n = 0, None, 0
    names = ['normal sprite', 'scaled sprite', 'distorted sprite', 'distorted sprite (3)', 'polygon', 'polyline', 'line', 'polyline (7)',
             'user clip', 'system clip', 'local coordinates', 'user clip (B)', '?C', '?D', '?E', '?F']
    while n < 200:
        c = r16(addr)
        if c & 0x8000:
            print(f'{addr:05x}: end ({c:04x})'); break
        pm = r16(addr + 4)
        print(f'{addr:05x}: {c:04x} {names[c & 15]:22s} jp {(c >> 12) & 7} link {r16(addr + 2) * 8:05x} pmod {pm:04x} (colour {(pm >> 3) & 7} calc {pm & 7}) colr {r16(addr + 6):04x}'
              f' srca {r16(addr + 8) * 8:05x} size {((r16(addr + 10) >> 8) & 63) * 8}x{r16(addr + 10) & 255}'
              f' A {s16(addr + 12)},{s16(addr + 14)} B {s16(addr + 16)},{s16(addr + 18)} C {s16(addr + 20)},{s16(addr + 22)} D {s16(addr + 24)},{s16(addr + 26)} grda {r16(addr + 28) * 8:05x}')
        jp = (c >> 12) & 3
        nxt = (addr + 0x20) & 0x7FFFF
        if jp == 1:
            nxt = (r16(addr + 2) * 8) & 0x7FFE0
        elif jp == 2:
            if ret is None:
                ret = nxt
            nxt = (r16(addr + 2) * 8) & 0x7FFE0
        elif jp == 3 and ret is not None:
            nxt, ret = ret, None
        addr = nxt
        n += 1


# ---------------------------------------------------------------- the check

def states():
    """Every class's five states of seed 1, made once"""
    for c in CLASSES:
        if not os.path.exists(f'{STATES}/{c}-0004.v1s'):
            gen(c, 5, STATES, 1)
    return sorted(f'{STATES}/{f}' for f in os.listdir(STATES) if f.endswith('.v1s'))


def digests(runner, sts):
    run(runner, STATES, sts)
    out = {}
    for s in sts:
        name = os.path.basename(s)[:-4]
        out[name] = hashlib.sha1(load_o(f'{STATES}/out/{name}.{runner}')[1]).hexdigest()[:8]
        os.remove(f'{STATES}/out/{name}.{runner}')
    return out


def digest(path):
    sts = states()
    m, y = digests('mdfn', sts), digests('ymir', sts)
    with gzip.open(path, 'wt') as f:
        for name in sorted(m):
            f.write(f'{name} {m[name]} {y[name]}\n')


def check(path):
    sts = states()
    want = {}
    for line in gzip.open(path, 'rt'):
        name, m, y = line.split()
        want[name] = (m, y)
    got = digests('yab', sts)
    if sorted(got) != sorted(want):
        sys.exit('the digests are for other states')
    same = bug = refs = ym = yy = 0
    outcomes = hashlib.sha1()
    for name in sorted(got):
        m, y = want[name]
        g = got[name]
        if m != y:
            refs += 1; ym += g == m; yy += g == y
            o = 2 + (g == m) + 2 * (g == y)
        elif g == m:
            same += 1; o = 0
        else:
            bug += 1; o = 1
        outcomes.update(f'{name}{o}'.encode())
    print(f'{len(got)} states: {same} drawn as the references, {bug} differ where they agree, '
          f'{refs} where they differ ({ym} as Mednafen, {yy} as Ymir); outcomes {outcomes.hexdigest()[:8]}')


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) <= 2 and a and a[0] == 'check':
        check(a[1] if len(a) > 1 else DIGESTS)
    elif len(a) == 2 and a[0] == 'digest':
        digest(a[1])
    elif len(a) >= 4 and a[0] == 'gen':
        gen(a[1], int(a[2]), a[3], int(a[4]) if len(a) > 4 else 1)
    elif len(a) >= 2 and a[0] == 'cmp':
        cmp(a[1], a[2:] or ['yab', 'mdfn', 'ymir'])
    elif len(a) >= 2 and a[0] == 'show':
        show(a[1], a[2:] or ['yab', 'mdfn', 'ymir'])
    elif len(a) == 2 and a[0] == 'list':
        listing(a[1])
    else:
        print(__doc__); sys.exit(2)
