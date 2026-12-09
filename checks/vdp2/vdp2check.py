# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
"""The VDP2 check: Yabanjin's VDP2 renderer against Mednafen's and Ymir's, field by field.

  vdp2check.py check TARGET   the states (made once into $CHECKS_OUT/vdp2/states), drawn by
                              $CHECKS_OUT/vdp2/yab-TARGET and compared with the digests
  vdp2check.py digest         the references' digests of the states, into digests/

Seven groups of 150 random states (gen.py), each group with its own features turned on half the
time. A state is one field's registers, VRAM, colour RAM and VDP1 framebuffer; a runner draws
the field from the frame's registers alone.

What is compared: the picture at 5 bits a channel (the core's picture is RGB565 with green's low
bit 0; the references' 8 bits are cut to 5), on the dots where Mednafen and Ymir agree. For each
state the digests hold the state's own hash, the picture's size, the dots where the references
agree (a compressed mask, or 'all') and a hash of their picture on those dots. A state differs
when Yabanjin's picture on those dots has another hash.

The summary also gives a hash of all of Yabanjin's pictures, every dot. The x64 and a64 builds
(the latter compositing with NEON) give the same lines.
"""
import base64
import gzip
import hashlib
import os
import subprocess
import sys
import zlib
from concurrent.futures import ThreadPoolExecutor

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen  # noqa: E402
import v2s  # noqa: E402

OUT = os.path.join(os.environ.get('CHECKS_OUT', os.path.join(HERE, '..', 'out')), 'vdp2')
STATES = os.path.join(OUT, 'states')
DIGESTS = os.path.join(HERE, 'digests', 'groups-150.txt.gz')
JOBS = int(os.environ.get('JOBS', str(os.cpu_count() or 4)))
GROUPS = [('base', ''), ('screens', 'hires interlace pal crmd bitmap char2 pn2 colors plane tpon'),
          ('scroll', 'frac zoom reduce linescroll lsinterval vcs mosaic'),
          ('colour', 'prio sfprio cc ccadd ccsecond ccext ccblur sfcc linecolor coloffs shadow'),
          ('windows', 'win linewin sprwin ccwin winodd'), ('sprites', 'sprrgb spr8 sprcc fbrot'),
          ('rotation', 'backline rbg0 rotate rotover rpmd coef coefdot rotfree')]
N = 150


def states():
    """Every group's states, made once; [(group, path)]"""
    out = []
    for k, (name, feats) in enumerate(GROUPS):
        d = f'{STATES}/{name}'
        os.makedirs(d, exist_ok=True)
        opts = gen.parse_opts([f + '=0.5' for f in feats.split()])
        for i in range(N):
            p = f'{d}/{i:05d}.v2s'
            if not os.path.exists(p):
                gen.make(100 + k, i, opts).save(p + '.new')
                os.replace(p + '.new', p)
            out.append((name, p))
    return out


def run(runner, paths, env=None, qemu=None):
    """The runner over the states, JOBS at a time; pictures as <group>-<index>.<suffix> in OUT/pics
    (yab, mdfn or ymir)"""
    pics = f'{OUT}/pics'
    os.makedirs(pics, exist_ok=True)
    e = dict(os.environ, **(env or {}))
    links = []
    for g, p in paths:
        link = f'{pics}/{g}-{os.path.basename(p)}'
        if not os.path.lexists(link):
            os.symlink(os.path.abspath(p), link)
        links.append(link)
    k = max(1, (len(links) + JOBS - 1) // JOBS)
    parts = [links[i:i + k] for i in range(0, len(links), k)]

    def one(part):
        r = subprocess.run([*([qemu] if qemu else []), f'{OUT}/{runner}', pics, *part], env=e, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        if r.returncode:
            sys.exit(f'{runner}: exit {r.returncode}: {r.stderr[-400:]}')
    with ThreadPoolExecutor(JOBS) as ex:
        list(ex.map(one, parts))
    return pics


def rows(p, pic):
    """The picture's rows that count: in double interlace, the state's own field"""
    with open(p, 'rb') as f:
        hdr = f.read(18)
    flags = int.from_bytes(hdr[4:8], 'little')
    tvmd = int.from_bytes(hdr[16:18], 'little')
    if (tvmd >> 6 & 3) == 3:
        return pic[(1 if flags & v2s.ODD else 0)::2]
    return pic


def take(pics, g, p, suffix):
    """A runner's picture of a state, or None"""
    try:
        pic, _ = v2s.read_pic(f'{pics}/{g}-{os.path.basename(p)[:-4]}.{suffix}')
    except (OSError, AssertionError):
        return None
    return rows(p, pic)


def state_hash(p):
    return hashlib.sha1(open(p, 'rb').read()).hexdigest()[:8]


def dots_hash(pic, mask):
    return hashlib.sha1(np.ascontiguousarray(pic[mask]).tobytes()).hexdigest()[:8]


def digest():
    sts = states()
    pics = run('mdfn', sts)
    run('ymir', sts)
    os.makedirs(os.path.dirname(DIGESTS), exist_ok=True)
    with gzip.open(DIGESTS, 'wt') as f:
        for g, p in sts:
            m, r = take(pics, g, p, 'mdfn'), take(pics, g, p, 'ymir')
            name = f'{g}/{os.path.basename(p)[:-4]}'
            if m is None or r is None or m.shape != r.shape:
                f.write(f'{name} {state_hash(p)} err\n')
                continue
            m5, r5 = m & 0xF8F8F8, r & 0xF8F8F8
            agree = m5 == r5
            if agree.all():
                mask = 'all'
            else:
                mask = base64.b64encode(zlib.compress(np.packbits(agree).tobytes(), 9)).decode()
            f.write(f'{name} {state_hash(p)} {m.shape[1]}x{m.shape[0]} {mask} {dots_hash(m5, agree)}\n')


def check(target):
    sts = states()
    want = {}
    for line in gzip.open(DIGESTS, 'rt'):
        f = line.split()
        want[f[0]] = f[1:]
    # Yabanjin draws from the frame's registers alone, as the references do
    pics = run(f'yab-{target}', sts, env={'YABFUZZ_FLAT': '1'}, qemu=os.environ.get('VDP2_QEMU'))
    by = {g: [0, 0, 0] for g, _ in GROUPS}
    outcomes = hashlib.sha1()
    flat = hashlib.sha1()
    for g, p in sts:
        name = f'{g}/{os.path.basename(p)[:-4]}'
        w = want.get(name)
        if not w or w[0] != state_hash(p):
            sys.exit(f'{name}: not the state the digests were made from')
        flat.update(open(f'{pics}/{g}-{os.path.basename(p)[:-4]}.yab', 'rb').read())
        if w[1] == 'err':
            o = 'e'
            by[g][2] += 1
        else:
            width, height = (int(x) for x in w[1].split('x'))
            y = take(pics, g, p, 'yab')
            if w[2] == 'all':
                agree = np.ones((height, width), bool)
            else:
                agree = np.unpackbits(np.frombuffer(zlib.decompress(base64.b64decode(w[2])), np.uint8))[:width * height].reshape(height, width).astype(bool)
                by[g][1] += 1
            if y is None or y.shape != (height, width) or dots_hash(y, agree) != w[3]:
                o = 'd'
                by[g][0] += 1
            else:
                o = 's'
        outcomes.update(f'{name}{o}'.encode())
    print('differ/references differ/no reference picture of 150: ' +
          ', '.join(f'{g} {a}/{b}/{c}' for g, (a, b, c) in by.items()) + f'; outcomes {outcomes.hexdigest()[:8]}; pictures {flat.hexdigest()[:8]}')


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) == 2 and a[0] == 'check':
        check(a[1])
    elif a == ['digest']:
        digest()
    else:
        print(__doc__)
        sys.exit(2)
