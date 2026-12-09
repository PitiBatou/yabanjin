# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
# The VDP2 check: random states within what Sega's VDP2 User's Manual allows, feature by feature.
#
# make(seed, index, opts) -> v2s.State. A state starts from a base every renderer must agree
# on (cell-format NBGs of 16 or 256 colours with whole-dot scroll, a sprite layer of palette dots,
# a single back colour, distinct priorities, VRAM cycle patterns that give every screen the
# accesses the manual asks for), and each feature in opts is then switched on with its
# probability (0..1; `feature=1` forces it, absent = 0):
#
#   hires interlace pal crmd bitmap char2 pn2 colors plane tpon      what a screen is made of
#   frac zoom reduce linescroll lsinterval vcs mosaic               scroll and coordinate steps
#   prio sfprio                                                      priorities
#   cc ccadd ccsecond ccext ccblur sfcc linecolor coloffs shadow     colour calculation and offset
#   win linewin sprwin ccwin winodd                                  windows
#   sprrgb spr8 sprcc fbrot                                          the sprite layer
#   backline rbg0 rotate rotover rpmd coef coefdot rotfree           back screen, rotation
#   badcyc dispoff vresx                                             outside the manual's rules
#   cgwrap                                                           inside them, the references apart
#
# VRAM is random data with holes (transparent dots and cells); the tables a state uses (pattern
# names, line scroll, rotation parameters, coefficients, windows, back and line colours) are
# written over it.
import numpy as np

import fields
import v2s

F = fields


class Gen:
    def __init__(self, seed, index, opts):
        self.rng = np.random.default_rng([seed, index])
        self.o = opts
        self.s = v2s.State()
        self.used = []          # (start, end) byte ranges of VRAM given to tables
        self.notes = []

    # --- helpers
    def p(self, name):
        v = float(self.o.get(name, 0))
        return v >= 1 or (v > 0 and self.rng.random() < v)

    def ri(self, lo, hi):
        """An integer in [lo, hi]."""
        return int(self.rng.integers(lo, hi + 1))

    def pick(self, xs):
        return xs[self.ri(0, len(xs) - 1)]

    def put(self, name, v):
        F.put(self.s, name, v)

    def get(self, name):
        return F.get(self.s, name)

    def alloc(self, size, banks=(0, 1, 2, 3), align=2):
        """A free VRAM range of `size` bytes inside one of `banks` (128 KB each)."""
        for _ in range(200):
            b = self.pick(list(banks))
            a = b * 0x20000 + self.ri(0, (0x20000 - size) // align) * align
            if all(a + size <= u or a >= v for u, v in self.used):
                self.used.append((a, a + size))
                return a
        raise RuntimeError('VRAM full')

    def words(self, addr, values):
        v = np.asarray(values, dtype='>u2')
        self.s.vram[addr:addr + v.size * 2] = np.frombuffer(v.tobytes(), 'u1')

    # --- memory
    def fill_memory(self):
        r = self.rng
        v = r.integers(0, 256, 0x80000, dtype=np.uint8)
        # holes: whole 32-byte blocks, single bytes, single nibbles
        blocks = r.random(0x80000 // 32) < 0.25
        v[np.repeat(blocks, 32)] = 0
        k = r.random(0x80000)
        v[k < 0.12] = 0
        v[(k >= 0.12) & (k < 0.22)] &= 0x0F
        v[(k >= 0.22) & (k < 0.32)] &= 0xF0
        self.s.vram[:] = v
        self.s.cram[:] = r.integers(0, 256, 0x1000, dtype=np.uint8)

    # --- screen mode
    def screen_mode(self):
        s = self.s
        hres = self.ri(0, 1)
        if self.p('hires'):
            hres |= 2
        lsmd = 3 if self.p('interlace') else 0
        pal = self.p('pal')
        vres = self.ri(0, 2 if pal else 1)
        if self.p('vresx'):
            vres = self.ri(2, 3)   # NTSC's 256-line settings, and the unused one
        if pal:
            s.flags |= v2s.PAL
        self.put('DISP', 0 if self.p('dispoff') else 1)
        self.put('HRESO', hres)
        self.put('VRESO', vres)
        self.put('LSMD', lsmd)
        self.put('BDCLMD', self.ri(0, 1))
        if lsmd == 3 and self.ri(0, 1):
            s.flags |= v2s.ODD
        self.hires = bool(hres & 2)
        self.width = (352 if hres & 1 else 320) << (1 if hres & 2 else 0)
        self.lines = (224, 240, 256, 256)[vres]
        self.crmd = self.pick([1, 2]) if self.p('crmd') else self.pick([0, 0, 1])
        self.put('CRMD', self.crmd)
        # VRAM partition at random: an unpartitioned half follows its first bank's pattern
        self.put('VRAMD', self.ri(0, 1))
        self.put('VRBMD', self.ri(0, 1))
        if self.crmd == 0:
            # mode 0 keeps 1,024 colours: the upper half of the state mirrors the lower, as a
            # write in this mode leaves it
            s.cram[0x800:] = s.cram[:0x800]

    def logical_banks(self):
        """Lists of physical banks that share a cycle pattern."""
        a = [[0], [1]] if self.get('VRAMD') else [[0, 1]]
        b = [[2], [3]] if self.get('VRBMD') else [[2, 3]]
        return a + b

    # --- the rotation scroll screen
    def rotation_banks(self):
        """RBG0's VRAM banks (RAMCTL's RDBS): which logical banks hold its character data, its
        pattern names and its coefficients; the normal scroll screens get the others."""
        self.rot = None
        if not self.p('rbg0'):
            return
        lb = self.logical_banks()
        r = dict(bitmap=self.p('bitmap'), chcn=0, char2=self.p('char2'), pn1=not self.p('pn2'), aux=self.ri(0, 1),
                 coef=self.p('coef'), rbg1=False)
        if self.p('colors'):
            r['chcn'] = self.pick([1, 1, 2, 3, 4])
        elif self.ri(0, 1):
            r['chcn'] = 1
        order = self.rng.permutation(len(lb)).tolist()
        r['cg_l'] = order.pop()
        r['pn_l'] = None if r['bitmap'] else order.pop()
        # coefficients in VRAM want a bank of their own; in colour RAM (CRKTE) they want mode 1
        r['coef_l'] = None
        r['coef_cram'] = False
        if r['coef']:
            if order and self.ri(0, 2):
                r['coef_l'] = order.pop()
            elif self.crmd == 1:
                r['coef_cram'] = True
            else:
                r['coef'] = False
        roles = {r['cg_l']: 3}
        if r['pn_l'] is not None:
            roles[r['pn_l']] = 2
        if r['coef_l'] is not None:
            roles[r['coef_l']] = 1
        names = ['RDBSA0', 'RDBSA1', 'RDBSB0', 'RDBSB1']
        for li, l in enumerate(lb):
            for b in l:
                # an unpartitioned half follows its first bank's field; the other holds junk
                self.put(names[b], roles.get(li, 0) if b == l[0] else self.ri(0, 3))
        self.put('CRKTE', int(r['coef_cram']))
        r['free'] = [li for li in range(len(lb)) if li not in roles]
        self.rot = r

    def fx(self, v, frac):
        """A real number as a fixed-point field with `frac` fraction bits."""
        return int(round(v * (1 << frac)))

    def rotation(self):
        r = self.rot
        if r is None:
            return
        lb = self.lb
        self.put('R0ON', 1)
        self.put('R0CHCN', r['chcn'])
        self.put('R0PRIN', self.ri(1, 7))
        self.put('R0CAOS', self.ri(0, 7))
        if self.p('tpon'):
            self.put('R0TPON', 1)
        cg_bank = self.pick(lb[r['cg_l']])
        d = dict(chcn=r['chcn'], char2=r['char2'])
        if r['bitmap']:
            self.put('R0BMEN', 1)
            self.put('R0BMSZ', self.ri(0, 1))
            self.put('R0BMP', self.ri(0, 7))
            self.put('R0BMCC', self.ri(0, 1))
            self.put('R0BMPR', self.ri(0, 1))
            self.put('RAMP', cg_bank)
            self.put('RBMP', cg_bank)
        else:
            pn1, char2, aux = r['pn1'], r['char2'], r['aux']
            unit = 1 << (14 - (1 if pn1 else 0) - (2 if char2 else 0))
            side = 32 if char2 else 64
            size32 = (self.COLORS[r['chcn']] // 4) * (4 if char2 else 1)
            splt, spcn = self.ri(0, 7), self.ri(0, 31)
            if pn1 and not (aux and char2):
                spcn = (spcn & ~0x0C) | (cg_bank << 2)
            self.s['PNCR'] = (0x8000 if pn1 else 0) | (aux << 14) | (self.ri(0, 3) << 8) | (splt << 5) | spcn
            self.put('R0CHSZ', int(char2))
            for ab in 'AB':
                plsz = self.pick([0, 1, 3]) if self.p('plane') else 0
                pages = {0: 1, 1: 2, 3: 4}[plsz]
                self.put(f'R{ab}PLSZ', plsz)
                self.put(f'R{ab}OVR', self.ri(0, 3) if self.p('rotover') else 0)
                self.s[f'OVPNR{ab}'] = self.ri(0, 0xFFFF)
                per_bank = 0x20000 // unit
                maps, mp_hi = [], None
                for k in range(16):
                    if k and self.ri(0, 3):
                        maps.append(self.pick(maps))
                        continue
                    for _ in range(200):
                        b = self.pick(lb[r['pn_l']])
                        mv = (b * per_bank + self.ri(0, per_bank // pages - 1) * pages) & 0x1FF
                        a0 = mv * unit
                        free = mv in maps or all(a0 + unit * pages <= u or a0 >= v for u, v in self.used)
                        if free and (mp_hi is None or (mv >> 6) == mp_hi):
                            mp_hi = mv >> 6
                            break
                    else:
                        if not maps:
                            raise RuntimeError('no room for a rotation plane')
                        mv = maps[0]
                    if mv not in maps:
                        self.used.append((mv * unit, mv * unit + unit * pages))
                    maps.append(mv)
                self.put(f'R{ab}MP', mp_hi)
                for k, name in enumerate('ABCDEFGHIJKLMNOP'):
                    self.put(f'R{ab}MP{name}', maps[k] & 0x3F)
                for mv in set(maps):
                    addr = ((mv & ~(pages - 1 if pages > 1 else 0)) * unit) & 0x7FFFF
                    cnt = side * side * pages
                    if pn1:
                        if not aux:
                            top = (0x3FF - size32) if not char2 else ((0xFFF - size32) >> 2) & 0x3FF
                            w = self.rng.integers(0, max(1, top) + 1, cnt) | self.rng.integers(0, 4, cnt) << 10
                        elif not char2:
                            w = self.rng.integers(0, 0xFFF - size32 + 1, cnt)
                        else:
                            w = self.rng.integers(0, ((0xFFF - size32) >> 2) + 1, cnt) | cg_bank << 10
                        self.words(addr, w | self.rng.integers(0, 16, cnt) << 12)
                    else:
                        w = np.empty(cnt * 2, np.int64)
                        w[0::2] = self.rng.integers(0, 0x10000, cnt) & 0xF07F
                        w[1::2] = self.char_number(d, cg_bank, cnt) & 0x7FFF
                        self.words(addr, w)
        # the two rotation parameter tables
        a = self.alloc(0x100, align=0x100)
        self.put('RPTAH', a >> 17)
        self.put('RPTAW', (a >> 2) & 0x7FFF)
        free = self.p('rotfree')
        for t in range(2):
            base = a + t * 0x80
            if free:
                self.s.vram[base:base + 0x60] = self.rng.integers(0, 256, 0x60, dtype=np.uint8)
                continue
            ang = self.rng.uniform(-3.2, 3.2) if self.p('rotate') else 0.0
            sc = self.rng.uniform(0.3, 3.0) if self.p('rotate') else 1.0
            c, sn = np.cos(ang) * sc, np.sin(ang) * sc
            tilt = self.rng.uniform(-0.5, 0.5) if self.p('rotate') and self.ri(0, 2) == 0 else 0.0

            def long(off, v):       # a 32-bit entry: 16 fraction bits in the file's units
                v &= 0xFFFFFFFF
                self.words(base + off, [v >> 16, v & 0xFFFF])
            def word(off, v):
                self.words(base + off, [v & 0xFFFF])
            fr = 16
            long(0x00, self.fx(self.rng.uniform(-200, 800), fr))            # Xst
            long(0x04, self.fx(self.rng.uniform(-200, 800), fr))            # Yst
            long(0x08, self.fx(self.rng.uniform(-100, 300) if tilt else 0, fr))   # Zst
            long(0x0C, self.fx(tilt * self.rng.uniform(-1, 1), fr))         # dXst
            long(0x10, self.fx(1.0 + (self.rng.uniform(-0.5, 0.5) if self.p('rotate') else 0), fr))  # dYst
            long(0x14, self.fx(1.0 + (self.rng.uniform(-0.5, 0.5) if self.p('rotate') else 0), fr))  # dX
            long(0x18, self.fx(tilt * self.rng.uniform(-1, 1), fr))         # dY
            for i, m in enumerate((c, -sn, tilt, sn, c, tilt * 0.5)):       # A B C D E F
                long(0x1C + i * 4, self.fx(m, fr))
            for i in range(3):
                word(0x34 + i * 2, self.ri(-200, 400) if self.p('rotate') else 0)       # Px Py Pz
                word(0x3C + i * 2, self.ri(-200, 400) if self.p('rotate') else 0)       # Cx Cy Cz
            long(0x44, self.fx(self.rng.uniform(-300, 900), fr))            # Mx
            long(0x48, self.fx(self.rng.uniform(-300, 900), fr))            # My
            long(0x4C, self.fx(self.rng.uniform(0.3, 3.0) if self.p('rotate') else 1.0, fr))   # kx
            long(0x50, self.fx(self.rng.uniform(0.3, 3.0) if self.p('rotate') else 1.0, fr))   # ky
            long(0x54, self.fx(self.rng.uniform(0, 64), fr))                # KAst (see the coefficients below)
            long(0x58, self.fx(self.rng.uniform(0, 2), fr))                 # dKAst
            long(0x5C, self.fx(self.rng.uniform(0, 1) if self.p('coefdot') else 0, fr))   # dKAx
        self.put('RPMDF', self.pick([0, 0, 1]) if not self.p('rpmd') else self.ri(0, 3))
        for ab in 'AB':
            self.put(f'R{ab}XSTRE', 1)
            self.put(f'R{ab}YSTRE', 1)
            self.put(f'R{ab}KASTRE', 1)
        if r['coef']:
            for t, ab in enumerate('AB'):
                one_word = self.ri(0, 1)
                self.put(f'R{ab}KTE', self.ri(0, 1) if ab == 'B' else 1)
                self.put(f'R{ab}KDBS', one_word)
                self.put(f'R{ab}KMD', self.ri(0, 3))
                self.put(f'R{ab}KLCE', self.ri(0, 1) if self.p('linecolor') else 0)
                if r['coef_l'] is not None and not free:
                    # the table's start in its bank: KTAOF counts 64 K entries, KAst the rest; a
                    # two-word entry's address is twice its number
                    bank = self.pick(lb[r['coef_l']])
                    if one_word:
                        self.put(f'R{ab}KTAOS', bank | self.ri(0, 1) << 2)
                        ka = self.ri(0, 0xF000)
                    else:
                        self.put(f'R{ab}KTAOS', bank >> 1 | self.ri(0, 3) << 1)
                        ka = (bank & 1) << 15 | self.ri(0, 0x7000)
                    v = ka << 16 | self.ri(0, 0xFFFF)
                    self.words(a + t * 0x80 + 0x54, [v >> 16, v & 0xFFFF])

    # --- normal scroll screens
    COLORS = {0: 4, 1: 8, 2: 16, 3: 16, 4: 32}      # CHCN -> bits a dot
    CG_ACCESSES = {0: 1, 1: 2, 2: 4, 3: 4, 4: 8}

    def choose_screens(self):
        """Which NBGs are on, and what each is made of (the manual's display limits kept)."""
        n_on = [self.rng.random() < 0.75 for _ in range(4)]
        if not any(n_on):
            n_on[self.ri(0, 3)] = True
        scr = {}
        for n in range(4):
            if not n_on[n]:
                continue
            d = dict(n=n, bitmap=False, chcn=0, char2=False, pn1=True, aux=0, plsz=0, reduce=0)
            if self.p('colors'):
                d['chcn'] = self.pick([1, 1, 2, 3, 4] if n == 0 else [1, 1, 2, 3] if n == 1 else [1])
            elif self.ri(0, 2) == 0:
                d['chcn'] = 1
            if n < 2 and self.p('bitmap'):
                d['bitmap'] = True
                d['bmsz'] = self.ri(0, 3)
            d['char2'] = self.p('char2')
            d['pn1'] = not self.p('pn2')
            d['aux'] = self.ri(0, 1)
            if self.p('plane'):
                d['plsz'] = self.pick([0, 1, 3])
            if n < 2 and self.p('reduce'):
                # reduction: up to 1/2 for 16 or 256 colours, up to 1/4 for 16
                d['reduce'] = self.pick([1, 2]) if d['chcn'] == 0 else 1 if d['chcn'] == 1 else 0
            scr[n] = d
        # display limits (manual 4.1 and Table 5.2)
        if 0 in scr and scr[0]['chcn'] == 4:
            for n in (1, 2, 3):
                scr.pop(n, None)
        if 0 in scr and (scr[0]['chcn'] in (2, 3) or scr[0]['reduce'] == 2 or
                         (scr[0]['reduce'] == 1 and scr[0]['chcn'] == 1)):
            scr.pop(2, None)
        if 1 in scr and (scr[1]['chcn'] in (2, 3) or scr[1]['reduce'] == 2 or
                         (scr[1]['reduce'] == 1 and scr[1]['chcn'] == 1)):
            scr.pop(3, None)
        return scr

    # character pattern access timings a pattern name access at T allows (manual Table 3.4)
    CG_OK_NORMAL = {0: (0, 1, 2, 4, 5, 6, 7), 1: (0, 1, 2, 3, 5, 6, 7), 2: (0, 1, 2, 3, 6, 7), 3: (0, 1, 2, 3, 7),
                    4: (0, 1, 2, 3), 5: (1, 2, 3), 6: (2, 3), 7: (3,)}
    # (hi-res: the manual also allows T0 after a pattern name at T2, and T0 and T1 after one at T3;
    # Ymir draws those a cell late and Mednafen doesn't: left to the `cgwrap` feature)
    CG_OK_HIRES = {0: (0, 1, 2), 1: (1, 2, 3), 2: (2, 3), 3: (3,)}
    CG_OK_HIRES_MANUAL = {0: (0, 1, 2), 1: (1, 2, 3), 2: (0, 2, 3), 3: (0, 1, 3)}

    def place_cycles(self, scr):
        """Gives each screen a pattern name bank and a character bank and fills the cycle
        patterns; returns False when the accesses don't fit."""
        lb = self.logical_banks()
        slots = 4 if self.hires else 8
        ok = (self.CG_OK_HIRES_MANUAL if self.p('cgwrap') else self.CG_OK_HIRES) if self.hires else self.CG_OK_NORMAL
        usable = list(range(len(lb))) if self.rot is None else self.rot['free']
        self.lb = lb
        if not usable:
            if scr:
                return False
            for b in ('A0', 'A1', 'B0', 'B1'):
                for t in range(8):
                    self.put(f'VCP{t}{b}', self.pick([0xE, 0xF]))
            return True
        for _ in range(60):
            grid = [[None] * slots for _ in lb]
            good = True
            for n, d in scr.items():
                red = 1 << d['reduce']
                cg_n = self.CG_ACCESSES[d['chcn']] * (red if d['chcn'] <= 1 else 1)
                pn_n = 0 if d['bitmap'] else red
                if d['bitmap']:
                    # a bitmap lies in the banks its size covers from its map offset
                    size = (512, 512, 1024, 1024)[d['bmsz']] * (256, 512, 256, 512)[d['bmsz']] * self.COLORS[d['chcn']] // 8
                    first = self.ri(0, 3)
                    nb = max(1, (size + 0x1FFFF) // 0x20000)
                    phys = sorted({(first + k) & 3 for k in range(nb)})
                    d['bm_bank'] = first
                    cg_l = sorted({i for i, l in enumerate(lb) if set(l) & set(phys)})
                    pn_l = None
                    if any(i not in usable for i in cg_l):
                        good = False
                        break
                else:
                    pn_l = self.pick(usable)
                    cg_l = [self.pick(usable)]
                d['pn_l'], d['cg_l'] = pn_l, cg_l
                # pattern name accesses first, at the earliest free timings of their bank
                pt = None
                if pn_n:
                    free = [t for t in range(slots) if grid[pn_l][t] is None]
                    if len(free) < pn_n:
                        good = False
                        break
                    use = sorted(self.rng.choice(free[:max(pn_n, min(len(free), 4))], pn_n, replace=False).tolist())
                    for t in use:
                        grid[pn_l][t] = n
                    pt = use[0]
                for l in cg_l:
                    allowed = ok[pt] if pt is not None else tuple(range(slots))
                    free = [t for t in allowed if t < slots and grid[l][t] is None]
                    if len(free) < cg_n:
                        good = False
                        break
                    for t in self.rng.choice(free, cg_n, replace=False).tolist():
                        grid[l][t] = 4 + n
                if not good:
                    break
            if good:
                break
        else:
            return False
        names = ['A0', 'A1', 'B0', 'B1']
        for b in range(4):
            li = next(i for i, l in enumerate(lb) if b in l)
            # an unpartitioned half's second register is not used: junk there must not matter
            own = lb[li][0] == b
            for t in range(8):
                code = grid[li][t] if (own and t < slots) else None
                self.put(f'VCP{t}{names[b]}', self.pick([0xE, 0xF]) if code is None else code)
        self.lb = lb
        return True

    def char_number(self, d, bank, count):
        """`count` character numbers whose data lies in VRAM bank `bank`."""
        size32 = (self.COLORS[d['chcn']] // 4) * (4 if d['char2'] else 1)   # 32-byte units a character takes
        lo, hi = bank * 0x1000, bank * 0x1000 + 0x1000 - size32
        return self.rng.integers(lo, hi + 1, count)

    def setup_cell(self, d):
        n = d['n']
        lb = self.lb
        cg_bank = self.pick(lb[d['cg_l'][0]])
        pn_banks = lb[d['pn_l']]
        pn1, char2, aux = d['pn1'], d['char2'], d['aux']
        unit = 1 << (14 - (1 if pn1 else 0) - (2 if char2 else 0))       # bytes of a page
        pages = {0: 1, 1: 2, 3: 4}[d['plsz']]
        side = 32 if char2 else 64
        ent = side * side
        maps = []
        planes = {}
        mp_hi = None
        for k in range(4):
            if k and self.ri(0, 2):
                maps.append(maps[0])
                continue
            for _ in range(200):
                b = self.pick(pn_banks)
                per_bank = 0x20000 // unit
                idx = self.ri(0, per_bank // pages - 1) * pages
                mv = (b * per_bank + idx) & 0x1FF
                a0 = mv * unit
                free = mv in maps or all(a0 + unit * pages <= u or a0 >= v for u, v in self.used)
                if free and (mp_hi is None or (mv >> 6) == mp_hi):
                    mp_hi = mv >> 6
                    break
            else:
                if not maps:
                    raise RuntimeError('no room for a plane')
                mv = maps[0]
            if mv not in maps:
                self.used.append((mv * unit, mv * unit + unit * pages))
            maps.append(mv)
        self.put(f'N{n}MP', mp_hi)
        for k, name in enumerate('ABCD'):
            self.put(f'N{n}MP{name}', maps[k] & 0x3F)
        self.put(f'N{n}PLSZ', d['plsz'])
        # A character's number: bits 13-12 are its VRAM bank. One-word pattern names take them
        # from the supplement bits, but for 12-bit numbers of 2x2-cell characters, where they are
        # the name's own top bits. The low part stops short of the bank's end by a character.
        size32 = (self.COLORS[d['chcn']] // 4) * (4 if char2 else 1)
        splt, spcn = self.ri(0, 7), self.ri(0, 31)
        if pn1 and not (aux and char2):
            spcn = (spcn & ~0x0C) | (cg_bank << 2)
        for mv in set(maps):
            addr = ((mv & ~(pages - 1 if pages > 1 else 0)) * unit) & 0x7FFFF
            cnt = ent * pages
            if pn1:
                if not aux:
                    top = (0x3FF - size32) if not char2 else ((0xFFF - size32) >> 2) & 0x3FF
                    w = self.rng.integers(0, max(1, top) + 1, cnt) | self.rng.integers(0, 4, cnt) << 10
                elif not char2:
                    w = self.rng.integers(0, 0xFFF - size32 + 1, cnt)
                else:
                    w = self.rng.integers(0, ((0xFFF - size32) >> 2) + 1, cnt) | cg_bank << 10
                w = w | self.rng.integers(0, 16, cnt) << 12
                self.words(addr, w)
            else:
                w = np.empty(cnt * 2, np.int64)
                w[0::2] = self.rng.integers(0, 0x10000, cnt) & 0xF07F
                w[1::2] = self.char_number(d, cg_bank, cnt) & 0x7FFF
                self.words(addr, w)
        r = f'PNCN{n}'
        self.s[r] = (0x8000 if pn1 else 0) | (aux << 14) | (self.ri(0, 3) << 8) | (splt << 5) | spcn
        if n < 2:
            self.put(f'N{n}CHSZ', int(char2))
            self.put(f'N{n}BMEN', 0)
        else:
            self.put(f'N{n}CHSZ', int(char2))

    def setup_bitmap(self, d):
        n = d['n']
        self.put(f'N{n}BMEN', 1)
        self.put(f'N{n}BMSZ', d['bmsz'])
        self.put(f'N{n}MP', d['bm_bank'])
        self.put(f'N{n}BMP', self.ri(0, 7))
        self.put(f'N{n}BMCC', self.ri(0, 1))
        self.put(f'N{n}BMPR', self.ri(0, 1))

    def screens(self):
        for _ in range(40):
            scr = self.choose_screens()
            if self.rot is not None and not self.rot['free']:
                scr = {}
            if self.place_cycles(scr):
                break
        else:
            scr = {0: dict(n=0, bitmap=False, chcn=0, char2=False, pn1=True, aux=0, plsz=0, reduce=0)}
            if self.rot is not None and not self.rot['free']:
                scr = {}
            if not self.place_cycles(scr):
                raise RuntimeError('no cycles')
        self.scr = scr
        prios = self.rng.permutation(7)[:4] + 1
        for n, d in scr.items():
            self.put(f'N{n}ON', 1)
            if n < 2:
                self.put(f'N{n}CHCN', d['chcn'])
            else:
                self.put(f'N{n}CHCN', d['chcn'])
            if d['bitmap']:
                self.setup_bitmap(d)
            else:
                self.setup_cell(d)
            self.put(f'N{n}PRIN', int(prios[n]) if not self.p('prio') else self.ri(0, 7))
            self.put(f'N{n}CAOS', self.ri(0, 7))
            if self.p('tpon'):
                self.put(f'N{n}TPON', 1)
            # scroll
            if n < 2:
                self.put(f'N{n}SCXI', self.ri(0, 0x7FF))
                self.put(f'N{n}SCYI', self.ri(0, 0x7FF))
                self.put(f'N{n}ZMXI', 1)
                self.put(f'N{n}ZMYI', 1)
                if self.p('frac'):
                    self.put(f'N{n}SCXD', self.ri(0, 255))
                    self.put(f'N{n}SCYD', self.ri(0, 255))
                if self.p('zoom') or d['reduce']:
                    lim = (0x100, 0x200, 0x400)[d['reduce']]
                    for axis in 'XY':
                        v = self.ri(1, lim if axis == 'X' else 0x700)
                        if axis == 'X' and d['reduce'] and self.ri(0, 1):
                            v = self.ri(0x101, lim)
                        self.put(f'N{n}ZM{axis}I', v >> 8)
                        self.put(f'N{n}ZM{axis}D', v & 0xFF)
                if d['reduce']:
                    self.put(f'N{n}ZMHF', 1)
                    self.put(f'N{n}ZMQT', 1 if d['reduce'] == 2 else 0)
            else:
                self.put(f'N{n}SCX', self.ri(0, 0x7FF))
                self.put(f'N{n}SCY', self.ri(0, 0x7FF))
        # the registers of screens that are off hold junk
        for n in range(4):
            if n not in scr:
                self.s[f'PNCN{n}'] = self.ri(0, 0xFFFF) & 0xC3FF
                self.put(f'N{n}PRIN', self.ri(0, 7))

    # --- line scroll, vertical cell scroll, mosaic
    def line_scroll(self):
        for n in (0, 1):
            if n not in self.scr or not self.p('linescroll'):
                continue
            x, y, z = self.ri(0, 1), self.ri(0, 1), self.ri(0, 1) if (self.p('zoom') or self.scr[n]['reduce']) else 0
            if not (x or y or z):
                x = 1
            lss = self.ri(1, 3) if self.p('lsinterval') else 0
            self.put(f'N{n}LSCX', x)
            self.put(f'N{n}LSCY', y)
            self.put(f'N{n}LZMX', z)
            self.put(f'N{n}LSS', lss)
            rows = self.lines * 2 + 4
            per = x + y + z
            a = self.alloc(rows * per * 4, align=2)
            frac = self.p('frac') or z
            lim = (0x100, 0x200, 0x400)[self.scr[n]['reduce']]
            vals = []
            for _ in range(rows):
                if x:
                    v = self.ri(0, 0x7FF) << 16 | (self.ri(0, 255) << 8 if frac else 0)
                    vals += [v >> 16, v & 0xFFFF]
                if y:
                    v = self.ri(0, 0x7FF) << 16 | (self.ri(0, 255) << 8 if frac else 0)
                    vals += [v >> 16, v & 0xFFFF]
                if z:
                    v = self.ri(1, lim) << 8
                    vals += [v >> 16, v & 0xFFFF]
            self.words(a, vals)
            self.put(f'N{n}LSTAH', a >> 17)
            self.put(f'N{n}LSTAW', (a >> 2) & 0x7FFF)
            # junk in the bits the registers don't have
            self.s[f'LSTA{n}U'] |= self.ri(0, 0x1FFF) << 3

    def mosaic(self):
        if not self.p('mosaic'):
            return
        self.put('MZSZH', self.ri(0, 15))
        self.put('MZSZV', self.ri(0, 15))
        for n in self.scr:
            if self.ri(0, 1):
                self.put(f'N{n}MZE', 1)

    # --- back screen, line colour screen
    def back(self):
        a = self.alloc((self.lines * 2 + 2) * 2)
        self.put('BKTAH', a >> 17)
        self.put('BKTAW', (a >> 1) & 0xFFFF)
        self.put('BKCLMD', 1 if self.p('backline') else 0)
        a = self.alloc((self.lines * 2 + 2) * 2)
        self.put('LCTAH', a >> 17)
        self.put('LCTAW', (a >> 1) & 0xFFFF)
        self.put('LCCLMD', self.ri(0, 1))

    # --- the sprite layer
    # the colour data bits of each sprite type (manual Figure 9.1)
    DC_MASK = [0x7FF, 0x7FF, 0x7FF, 0x7FF, 0x3FF, 0x7FF, 0x3FF, 0x1FF, 0x7F, 0x3F, 0x3F, 0x3F, 0xFF, 0xFF, 0xFF, 0xFF]

    def sprite(self):
        s, r = self.s, self.rng
        shadow = self.p('shadow')
        rgb = self.p('sprrgb')
        spr8 = self.hires and self.p('spr8')
        typ = self.ri(8, 15) if spr8 else self.ri(0, 7)
        if spr8:
            s.tvmr |= 1
        if self.sprwin and not spr8:
            typ = self.ri(2, 7)     # the types whose dots carry the window bit
            self.put('SPWINEN', 1)
        self.put('SPTYPE', typ)
        self.put('SPCLMD', int(rgb and not spr8))
        self.put('SPCAOS', self.ri(0, 7))
        pr = self.rng.permutation(7) + 1
        for i in range(8):
            self.put(f'S{i}PRIN', self.ri(0, 7) if self.p('prio') else int(pr[i % len(pr)]))
            self.put(f'S{i}CCRT', self.ri(0, 31))
        # framebuffer: rectangles of random dots over nothing
        if spr8:
            fb = np.zeros((256, 1024), np.uint8)
            for _ in range(self.ri(3, 12)):
                x0, y0 = self.ri(0, 700), self.ri(0, 250)
                w, h = self.ri(8, 300), self.ri(4, 120)
                v = r.integers(0, 256, fb[y0:y0 + h, x0:x0 + w].shape, dtype=np.uint8)
                if not shadow:
                    dc = self.DC_MASK[typ]
                    v[(v & dc) == dc - 1] |= 1
                fb[y0:y0 + h, x0:x0 + w] = v
            s.fb[:] = fb.reshape(-1)
        else:
            fb = np.zeros((256, 512), np.uint16)
            for _ in range(self.ri(3, 12)):
                x0, y0 = self.ri(0, 360), self.ri(0, 250)
                w, h = self.ri(8, 200), self.ri(4, 120)
                v = r.integers(0, 0x10000, fb[y0:y0 + h, x0:x0 + w].shape, dtype=np.uint16)
                if not rgb:
                    # the top bit of a palette dot is the sprite window's or the shadow's
                    if typ < 8 and not (shadow or self.sprwin):
                        v &= 0x7FFF
                elif self.ri(0, 1):
                    v |= 0x8000
                if not shadow:
                    # no normal shadow dots (colour data all ones but the last bit)
                    dc = self.DC_MASK[typ]
                    v[(v & dc) == dc - 1] |= 1
                fb[y0:y0 + h, x0:x0 + w] = v
            s.fb[:] = np.frombuffer(fb.astype('>u2').tobytes(), 'u1')

    # --- colour calculation, colour offset
    def color(self):
        if self.p('coloffs'):
            for n in ('N0', 'N1', 'N2', 'N3', 'R0', 'BK', 'SP'):
                self.put(f'{n}COEN', self.ri(0, 1))
                self.put(f'{n}COSL', self.ri(0, 1))
            for rname in ('COAR', 'COAG', 'COAB', 'COBR', 'COBG', 'COBB'):
                self.s[rname] = self.ri(0, 0x1FF)
        if self.p('cc'):
            for n in ('N0', 'N1', 'N2', 'N3', 'R0'):
                self.put(f'{n}CCEN', self.ri(0, 1))
                self.put(f'{n}CCRT', self.ri(0, 31))
            self.put('BKCCRT', self.ri(0, 31))
            self.put('LCCCRT', self.ri(0, 31))
            self.put('CCMD', int(self.p('ccadd')))
            self.put('CCRTMD', int(self.p('ccsecond')))
            if not self.hires:
                self.put('EXCCEN', int(self.p('ccext')))
        if self.p('sprcc'):
            self.put('SPCCEN', 1)
            self.put('SPCCCS', self.ri(0, 3))
            self.put('SPCCN', self.ri(0, 7))

    # --- windows
    def windows(self):
        if not (self.p('win') or self.p('linewin') or self.p('sprwin') or self.p('ccwin')):
            return
        xmax = 0x2C0 if self.width in (352, 704) else 0x280     # window X counts in hi-res dots
        for w in (0, 1):
            x0, x1 = sorted((self.ri(0, xmax), self.ri(0, xmax)))
            y0, y1 = sorted((self.ri(0, self.lines), self.ri(0, self.lines)))
            if self.p('winodd'):
                # ends before starts, positions past the screen
                x0, x1, y0, y1 = self.ri(0, 0x3FF), self.ri(0, 0x3FF), self.ri(0, 0x1FF), self.ri(0, 0x1FF)
            self.put(f'W{w}SX', x0)
            self.put(f'W{w}EX', x1)
            self.put(f'W{w}SY', y0)
            self.put(f'W{w}EY', y1)
            if self.p('linewin'):
                a = self.alloc((self.lines * 2 + 4) * 4, align=4)
                vals = []
                for _ in range(self.lines * 2 + 4):
                    a0, a1 = sorted((self.ri(0, xmax), self.ri(0, xmax)))
                    vals += [a0, a1]
                self.words(a, vals)
                self.put(f'W{w}LWE', 1)
                self.put(f'W{w}LWTAH', a >> 17)
                self.put(f'W{w}LWTAW', (a >> 2) & 0x7FFF)
        sprwin = self.p('sprwin')
        self.sprwin = sprwin
        names = ['N0', 'N1', 'N2', 'N3', 'R0', 'SP']
        if self.p('ccwin'):
            names.append('CC')
        for n in names:
            if self.p('win') or self.p('linewin'):
                for w in (0, 1):
                    if self.ri(0, 1):
                        self.put(f'{n}W{w}E', 1)
                    self.put(f'{n}W{w}A', self.ri(0, 1))
            if sprwin and n != 'SP' and self.ri(0, 1):
                self.put(f'{n}SWE', 1)
            self.put(f'{n}SWA', self.ri(0, 1))
            self.put(f'{n}LOG', self.ri(0, 1))

    # --- special priority, special colour calculation, line colour, shadow
    def special(self):
        if self.p('sfprio') or self.p('sfcc'):
            self.put('SFCDA', self.ri(0, 255))
            self.put('SFCDB', self.ri(0, 255))
            for n in ('N0', 'N1', 'N2', 'N3', 'R0'):
                self.put(f'{n}SFCS', self.ri(0, 1))
        if self.p('sfprio'):
            for n in ('N0', 'N1', 'N2', 'N3', 'R0'):
                self.put(f'{n}SPRM', self.ri(0, 2))
        if self.p('sfcc'):
            for n in ('N0', 'N1', 'N2', 'N3', 'R0'):
                self.put(f'{n}SCCM', self.ri(0, 3))
        if self.p('linecolor'):
            for n in ('N0', 'N1', 'N2', 'N3', 'R0', 'SP'):
                self.put(f'{n}LCEN', self.ri(0, 1))
            self.put('LCCCEN', self.ri(0, 1))
        if self.p('shadow'):
            for n in ('N0', 'N1', 'N2', 'N3', 'R0', 'BK'):
                self.put(f'{n}SDEN', self.ri(0, 1))
            self.put('TPSDSL', self.ri(0, 1))
        if self.p('ccblur') and not self.hires:
            self.put('BOKEN', 1)
            self.put('BOKN', self.ri(0, 6))

    def build(self):
        self.sprwin = False
        self.fill_memory()
        self.screen_mode()
        self.rotation_banks()
        self.screens()
        self.rotation()
        self.line_scroll()
        self.mosaic()
        self.back()
        self.windows()
        self.sprite()
        self.color()
        self.special()
        return self.s


def make(seed, index, opts):
    # a draw that finds no room in VRAM is thrown again
    for k in range(50):
        try:
            return Gen(seed, index + k * 1000003, opts).build()
        except RuntimeError:
            pass
    raise RuntimeError('no state')


def parse_opts(args):
    o = {}
    for a in args:
        k, _, v = a.partition('=')
        o[k] = float(v) if v else 1.0
    return o
