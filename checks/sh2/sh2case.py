# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
# The SH-2 check: the case and result files (case.h) from Python, and how the runners are started.
import os, struct, subprocess

NREG = 23
SR, GBR, VBR, MACH, MACL, PR, PC = range(16, 23)
REGNAMES = [f'R{i}' for i in range(16)] + ['SR', 'GBR', 'VBR', 'MACH', 'MACL', 'PR', 'PC']
WINDOWS = [(0x06010000, 0x4000), (0x00280000, 0x1000), (0x05C10000, 0x1000)]
CODE = WINDOWS[0][0]
F_DIVU = 1
F_SMC = 2
STATUS = ['ok', 'timeout', 'bad access', 'bad pc', 'exception', 'crash', 'skipped']
S_OK = 0

# OUT: the runners and the scratch files (CHECKS_OUT, by default checks/out/sh2)
OUT = os.environ.get('CHECKS_OUT', os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'out')) + '/sh2'
# YAB_QEMU: the emulator for a runner built for another CPU (qemu-arm for the 32-bit ARM one)
QEMU = os.environ.get('YAB_QEMU', 'qemu-aarch64')


class Case:
    """A starting state: reg[23], blocks {addr: bytes}, the end address, the references' step limit."""

    def __init__(self, id, reg, blocks, end_pc, steps=4000, flags=0):
        self.id, self.reg, self.blocks, self.end_pc, self.steps, self.flags = id, list(reg), dict(blocks), end_pc, steps, flags

    def pack(self):
        out = struct.pack('<4I23II', self.id, self.steps, self.end_pc, self.flags, *[r & 0xFFFFFFFF for r in self.reg], len(self.blocks))
        for addr, data in sorted(self.blocks.items()):
            out += struct.pack('<II', addr, len(data)) + bytes(data) + b'\0' * (-len(data) % 4)
        return out


def write_cases(path, cases):
    with open(path, 'wb') as f:
        f.write(struct.pack('<II', 0x43324853, len(cases)))
        for c in cases:
            f.write(c.pack())


def read_cases(path):
    cases = []
    with open(path, 'rb') as f:
        magic, n = struct.unpack('<II', f.read(8))
        assert magic == 0x43324853
        for _ in range(n):
            h = struct.unpack('<4I23II', f.read(112))
            blocks = {}
            for _ in range(h[27]):
                addr, ln = struct.unpack('<II', f.read(8))
                blocks[addr] = f.read(ln)
                f.read(-ln % 4)
            cases.append(Case(h[0], h[4:27], blocks, h[2], h[1], h[3]))
    return cases


class Result:
    def __init__(self, id, status, steps, reg, hash):
        self.id, self.status, self.steps, self.reg, self.hash = id, status, steps, list(reg), list(hash)

    def state(self):
        return (self.status, tuple(self.reg), tuple(self.hash))


def read_results(path):
    res = {}
    with open(path, 'rb') as f:
        magic, n = struct.unpack('<II', f.read(8))
        assert magic == 0x52324853
        while True:
            b = f.read(116)
            if len(b) < 116:
                break
            v = struct.unpack('<29I', b)
            res[v[0]] = Result(v[0], v[1], v[2], v[3:26], v[26:29])
    return res


def words(*ws):
    """16-bit words as the SH-2 stores them"""
    return b''.join(struct.pack('>H', w & 0xFFFF) for w in ws)


def longs(*ls):
    return b''.join(struct.pack('>I', l & 0xFFFFFFFF) for l in ls)


YAB_RUNS = ['int', 'drcm', 'drct', 'drcs']
YAB_NAMES = {'int': 'interpreter', 'drcm': 'recompiler', 'drct': 'recompiler, short slices', 'drcs': 'recompiler, slave'}


def yab_command(env=None, binary=None):
    """Yabanjin's runner: its command line and its environment. Under QEMU (yab), or with
    YAB_NATIVE=1 the runner built for this PC (yab-x64, build.sh x64; YAB= names another)"""
    binary = binary or os.environ.get('YAB')
    if os.environ.get('YAB_NATIVE'):
        return [binary or f'{OUT}/yab-x64'], {**os.environ, **(env or {})}
    cmd = [QEMU]
    for k, v in (env or {}).items():
        cmd += ['-E', f'{k}={v}']
    return cmd + [binary or f'{OUT}/yab'], None


def run_yab(cases_path, out_prefix, extra=(), env=None, binary=None):
    """Yabanjin's interpreter and recompiler; returns {run: {id: Result}}"""
    cmd, penv = yab_command(env, binary)
    cmd += [cases_path, out_prefix, *extra]
    for r in YAB_RUNS:
        if os.path.exists(f'{out_prefix}.{r}'):
            os.remove(f'{out_prefix}.{r}')
    p = subprocess.run(cmd, capture_output=True, text=True, env=penv)
    return {r: read_results(f'{out_prefix}.{r}') for r in YAB_RUNS}, p.stderr


def run_ref(name, cases_path, out_path, extra=()):
    """A reference on the PC (mdfn or ymir); returns {id: Result}"""
    p = subprocess.run([f'{OUT}/{name}', cases_path, out_path, *extra], capture_output=True, text=True)
    if p.returncode:
        raise SystemExit(f'{name}: {p.stderr[-2000:]}')
    return read_results(out_path)
