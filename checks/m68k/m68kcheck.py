#!/usr/bin/env python3
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
"""m68kcheck.py [-v] [NAME ...]: Yabanjin's 68000 (Musashi) over the SingleStepTests 680x0 tests.

The tests (github.com/SingleStepTests/680x0, 68000/v1) are fetched at a fixed commit into
$CHECKS_OUT/m68k-tests and checked against files.txt's hashes. For each file: the tests run, those
that end as the test says, and the others by what differs. A test whose expected end is an address
error (the stacked frame of exception 3) is counted apart: the core's Musashi is built without
address errors. Prints a line for each file with wrong results, then the totals.
-v prints the first failures of each kind with their registers.
RUNNER= the runner (build.sh), M68K_QEMU= an emulator to run it under, M68K_TESTS= another folder
holding the files."""
import collections, concurrent.futures, gzip, hashlib, json, os, struct, subprocess, sys, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
COMMIT = 'e0d5ece9670205cc84a0101081837deb446f86a3'
URL = f'https://raw.githubusercontent.com/SingleStepTests/680x0/{COMMIT}/68000/v1/'
OUT = os.environ.get('CHECKS_OUT', os.path.join(HERE, '..', 'out'))
TESTS = os.environ.get('M68K_TESTS') or os.path.join(OUT, 'm68k-tests', COMMIT[:12])
RUNNER = os.environ.get('RUNNER', os.path.join(OUT, 'm68k', 'm68ktest-x64'))
QEMU = os.environ.get('M68K_QEMU')
REGS = ['d0', 'd1', 'd2', 'd3', 'd4', 'd5', 'd6', 'd7', 'a0', 'a1', 'a2', 'a3', 'a4', 'a5', 'a6', 'usp', 'ssp', 'sr', 'pc']


def files():
    out = []
    for line in open(os.path.join(HERE, 'files.txt')):
        if line.strip() and not line.startswith('#'):
            h, name = line.split()
            out.append((name, h))
    return out


def fetch_one(name, h):
    path = os.path.join(TESTS, name)
    if os.path.exists(path) and hashlib.sha256(open(path, 'rb').read()).hexdigest() == h:
        return
    with urllib.request.urlopen(URL + name, timeout=120) as r:
        data = r.read()
    if hashlib.sha256(data).hexdigest() != h:
        raise SystemExit(f'{name}: the download does not match files.txt')
    with open(path + '.part', 'wb') as o:
        o.write(data)
    os.replace(path + '.part', path)


def fetch(todo):
    os.makedirs(TESTS, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(8) as ex:
        list(ex.map(lambda f: fetch_one(*f), todo))


def pack(t):
    i, f = t['initial'], t['final']
    out = [struct.pack('<4I', 0x5438364D, len(i['ram']), len(f['ram']), t['length'])]
    out.append(struct.pack('<21I', *[i[r] for r in REGS], *i['prefetch']))
    out.append(b''.join(struct.pack('<2I', a, v) for a, v in i['ram']))
    out.append(struct.pack('<19I', *[f[r] for r in REGS]))
    out.append(b''.join(struct.pack('<2I', a, v) for a, v in f['ram']))
    return b''.join(out)


def address_error(t):
    """The expected end is the address error exception: supervisor mode at the PC vector 3 holds
    (the tests' vector area is random: no other end lands there)."""
    ram = dict(map(tuple, t['initial']['ram']))
    v = [ram.get(12 + k) for k in range(4)]
    if None in v:
        return False
    return t['final']['pc'] == (v[0] << 24 | v[1] << 16 | v[2] << 8 | v[3]) and t['final']['sr'] & 0x2000 != 0


def run(path, verbose):
    tests = json.load(gzip.open(path))
    cmd = ([QEMU] if QEMU else []) + [RUNNER]
    r = subprocess.run(cmd, input=b''.join(pack(t) for t in tests), capture_output=True)
    if r.returncode or len(r.stdout) != len(tests) * 96:
        sys.exit(f'{path}: runner failed: {r.stderr[-200:]}')
    kinds = collections.Counter()
    shown = collections.Counter()
    ok = aerr = cyc = 0
    for n, t in enumerate(tests):
        res = struct.unpack_from('<24I', r.stdout, n * 96)
        mask = res[0] & 0xFFFFF
        if address_error(t):
            aerr += 1
            continue
        if res[0] & (1 << 20):
            cyc += 1
        if not mask:
            ok += 1
            continue
        what = ' '.join([REGS[b] for b in range(19) if mask >> b & 1] + (['mem'] if mask >> 19 & 1 else []))
        kinds[what] += 1
        if verbose and shown[what] < 2:
            shown[what] += 1
            print(f'    {t["name"]}: {what}')
            for b in range(19):
                if mask >> b & 1:
                    print(f'       {REGS[b]}: was {t["initial"][REGS[b]]:08x}, expected {t["final"][REGS[b]]:08x}, got {res[2 + b]:08x}')
            if mask >> 19 & 1:
                print(f'       memory {res[21]:06x}: expected {res[22]:02x}, got {res[23]:02x}')
    return len(tests), ok, aerr, cyc, kinds


def main():
    a = sys.argv[1:]
    verbose = a[:1] == ['-v']
    names = set(a[verbose:])
    todo = [f for f in files() if not names or f[0][:-8] in names]
    if not os.environ.get('M68K_TESTS'):
        fetch(todo)
    tot = collections.Counter()
    for name, _ in todo:
        n, ok, aerr, cyc, kinds = run(os.path.join(TESTS, name), verbose)
        tot.update(tests=n, ok=ok, aerr=aerr, cycles=cyc, bad=n - ok - aerr)
        bad = n - ok - aerr
        if bad or verbose:
            print(f'{name[:-8]}: {n} tests, {ok} right, {aerr} address errors, {bad} wrong, {cyc} with another cycle count'
                  + ('' if not bad else '; ' + '; '.join(f'{k}: {v}' for k, v in kinds.most_common(4))))
    print(f'{tot["tests"]} tests: {tot["ok"]} right, {tot["aerr"]} expect an address error, {tot["bad"]} wrong; '
          f'{tot["cycles"]} of the rest took another cycle count')


if __name__ == '__main__':
    main()
