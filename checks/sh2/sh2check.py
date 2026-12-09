#!/usr/bin/env python3
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# sh2check.py: Yabanjin's SH-2 (its interpreter and its recompiler) against the end states two
# references agree on: Mednafen 1.32.1's SH-2 and Ymir's. The references are not run here. Their
# agreed end state for each program is stored as a digest in digests/, so the check runs with
# Yabanjin's runner alone.
#
#   sh2check.py fuzz SEED N        N random programs from SEED (sh2gen.py)
#   sh2check.py hand [SET ...]     the programs written by hand (hand.py), every set or those named
#   sh2check.py digest fuzz SEED N / digest hand
#                                  runs the references (refs/, built into OUT) and writes the
#                                  digests the two commands above check against
#
# The runner is OUT/yab, run under QEMU (qemu-aarch64 from PATH). YAB=path names another runner;
# YAB_QEMU=path another emulator for it (qemu-arm for the 32-bit ARM runner); YAB_NATIVE=1 runs it
# on this machine (the x86-64 and 32-bit x86 runners). JOBS=n runs n runners at once (4).
#
# Each program's digest is the first 16 hex digits of the SHA-256 of its end state: the status,
# the 23 registers and the three memory windows' hashes. A program the references end differently
# is stored as "~", one either refuses as "-"; both count for nothing. A digest file's first line
# holds the SHA-256 of the programs themselves, so a change to the generator shows as a stale file
# instead of as differences.
import gzip, hashlib, os, struct, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sh2case import *
import sh2gen

HERE = os.path.dirname(os.path.abspath(__file__))
DIGESTS = f'{HERE}/digests'
JOBS = int(os.environ.get('JOBS', '4'))
YAB = os.environ.get('YAB')


def digest(r):
    """The end state of one result, as 16 hex digits"""
    st = struct.pack('<I23I3I', r.status, *[x & 0xFFFFFFFF for x in r.reg], *[x & 0xFFFFFFFF for x in r.hash])
    return hashlib.sha256(st).hexdigest()[:16]


def cases_hash(path):
    return hashlib.sha256(open(path, 'rb').read()).hexdigest()


def fuzz_cases(seed, n):
    return [sh2gen.gen(seed, i, {}) for i in range(n)]


def hand_cases(names):
    import hand
    return {name: hand.SETS[name]() for name in (names or hand.SETS)}


def run_refs(path, tag):
    return run_ref('mdfn', path, f'{tag}.mdfn'), run_ref('ymir', path, f'{tag}.ymir')


def agreed(ids, m, y):
    """Each program's token: the references' agreed digest, '~' where they differ, '-' refused"""
    out = {}
    for i in ids:
        a, b = m.get(i), y.get(i)
        if a is None or b is None or a.status != S_OK or b.status != S_OK:
            out[i] = '-'
        elif a.state() != b.state():
            out[i] = '~'
        else:
            out[i] = digest(a)
    return out


def write_digests(name, cases_path, tokens):
    os.makedirs(DIGESTS, exist_ok=True)
    with gzip.GzipFile(f'{DIGESTS}/{name}.txt.gz', 'wb', mtime=0) as f:
        f.write(f'cases {cases_hash(cases_path)}\n'.encode())
        for i, t in sorted(tokens.items()):
            f.write(f'{i} {t}\n'.encode())


def read_digests(name):
    with gzip.open(f'{DIGESTS}/{name}.txt.gz', 'rt') as f:
        head = f.readline().split()
        tokens = {}
        for line in f:
            i, t = line.split()
            tokens[int(i)] = t
    return head[1], tokens


def run_yab_parallel(cases, tag):
    """Yabanjin's four runs of these cases, split over JOBS runners: {run: {id: Result}}"""
    jobs = max(1, min(JOBS, len(cases) // 50 or 1))
    procs, res, err = [], {r: {} for r in YAB_RUNS}, ''
    for j in range(jobs):
        write_cases(f'{tag}.{j}.cases', cases[j::jobs])
        cmd, penv = yab_command(None, YAB)
        procs.append(subprocess.Popen(cmd + [f'{tag}.{j}.cases', f'{tag}.{j}.yab'], stdout=subprocess.DEVNULL,
                                      stderr=subprocess.PIPE, text=True, env=penv))
    for j, p in enumerate(procs):
        err += p.communicate()[1]
        for r in YAB_RUNS:
            if os.path.exists(f'{tag}.{j}.yab.{r}'):
                res[r].update(read_results(f'{tag}.{j}.yab.{r}'))
                os.remove(f'{tag}.{j}.yab.{r}')
        os.remove(f'{tag}.{j}.cases')
    return res, err


def check(name, cases, tag):
    """Checks these cases against digests/NAME; returns the number of programs that differ"""
    write_cases(f'{tag}.cases', cases)
    want, tokens = read_digests(name)
    if cases_hash(f'{tag}.cases') != want:
        print(f'{name}: the programs are not the ones digests/{name}.txt.gz was made from '
              f'(sh2check.py digest makes it again, with the references)')
        return 1
    valid = [c for c in cases if tokens.get(c.id, '-') not in ('-', '~')]
    res, err = run_yab_parallel(valid, tag)
    bad = {}
    for c in valid:
        for r in YAB_RUNS:
            got = res[r].get(c.id)
            if got is None or digest(got) != tokens[c.id]:
                bad.setdefault(c.id, []).append(r)
    refused = sum(1 for t in tokens.values() if t == '-')
    differ = sum(1 for t in tokens.values() if t == '~')
    print(f'{name}: {len(cases)} programs, {len(valid)} with the references agreeing, {differ} where they '
          f'differ, {refused} refused; differ by run ({" ".join(YAB_RUNS)}): '
          + ' '.join(str(sum(1 for v in bad.values() if r in v)) for r in YAB_RUNS))
    for i, runs in sorted(bad.items())[:20]:
        print(f'  program {i}: {", ".join(YAB_NAMES[r] for r in runs)}')
    if err.strip():
        print('  ' + '\n  '.join(err.strip().splitlines()[:8]))
    return len(bad)


def main(args):
    os.makedirs(OUT, exist_ok=True)
    if args[:1] == ['digest']:
        what = args[1:]
        if what[:1] == ['fuzz']:
            seed, n = int(what[1]), int(what[2])
            cases, name = fuzz_cases(seed, n), f'fuzz-{seed}-{n}'
            write_cases(f'{OUT}/{name}.cases', cases)
            m, y = run_refs(f'{OUT}/{name}.cases', f'{OUT}/{name}')
            write_digests(name, f'{OUT}/{name}.cases', agreed([c.id for c in cases], m, y))
        elif what[:1] == ['hand']:
            for s, cases in hand_cases(what[1:]).items():
                name = f'hand-{s}'
                write_cases(f'{OUT}/{name}.cases', cases)
                m, y = run_refs(f'{OUT}/{name}.cases', f'{OUT}/{name}')
                tokens = agreed([c.id for c in cases], m, y)
                write_digests(name, f'{OUT}/{name}.cases', tokens)
                if any(t in ('-', '~') for t in tokens.values()):
                    print(f'{name}: the references refuse or disagree on some of these programs')
        else:
            sys.exit('sh2check.py digest fuzz SEED N | digest hand [SET ...]')
        return 0
    if args[:1] == ['fuzz']:
        seed, n = int(args[1]), int(args[2])
        name = f'fuzz-{seed}-{n}'
        return 1 if check(name, fuzz_cases(seed, n), f'{OUT}/{name}') else 0
    if args[:1] == ['hand']:
        bad = 0
        for s, cases in hand_cases(args[1:]).items():
            bad += check(f'hand-{s}', cases, f'{OUT}/hand-{s}')
        return 1 if bad else 0
    sys.exit(__doc__ or 'sh2check.py fuzz SEED N | hand [SET ...] | digest ...')


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
