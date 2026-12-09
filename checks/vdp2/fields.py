# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
# The VDP2 check: the VDP2's register fields (Sega's names, VDP2 User's Manual), for mutation, shrinking
# and telling a difference's cause: FIELDS[name] = (register, shift, width).
FIELDS = {}


def _f(reg, spec):
    for item in spec.split():
        name, bits = item.split(':')
        if '-' in bits:
            hi, lo = (int(x) for x in bits.split('-'))
        else:
            hi = lo = int(bits)
        assert name not in FIELDS, name
        FIELDS[name] = (reg, lo, hi - lo + 1)


_f('TVMD', 'DISP:15 BDCLMD:8 LSMD:7-6 VRESO:5-4 HRESO:2-0')
_f('EXTEN', 'EXLTEN:9 EXSYEN:8 DASEL:1 EXBGEN:0')
_f('VRSIZE', 'VRAMSZ:15')
_f('RAMCTL', 'CRKTE:15 CRMD:13-12 VRBMD:9 VRAMD:8 RDBSB1:7-6 RDBSB0:5-4 RDBSA1:3-2 RDBSA0:1-0')
for _b in ('A0', 'A1', 'B0', 'B1'):
    _f(f'CYC{_b}L', f'VCP0{_b}:15-12 VCP1{_b}:11-8 VCP2{_b}:7-4 VCP3{_b}:3-0')
    _f(f'CYC{_b}U', f'VCP4{_b}:15-12 VCP5{_b}:11-8 VCP6{_b}:7-4 VCP7{_b}:3-0')
_f('BGON', 'R0TPON:12 N3TPON:11 N2TPON:10 N1TPON:9 N0TPON:8 R1ON:5 R0ON:4 N3ON:3 N2ON:2 N1ON:1 N0ON:0')
_f('MZCTL', 'MZSZV:15-12 MZSZH:11-8 R0MZE:4 N3MZE:3 N2MZE:2 N1MZE:1 N0MZE:0')
_f('SFSEL', 'R0SFCS:4 N3SFCS:3 N2SFCS:2 N1SFCS:1 N0SFCS:0')
_f('SFCODE', 'SFCDB:15-8 SFCDA:7-0')
_f('CHCTLA', 'N1CHCN:13-12 N1BMSZ:11-10 N1BMEN:9 N1CHSZ:8 N0CHCN:6-4 N0BMSZ:3-2 N0BMEN:1 N0CHSZ:0')
_f('CHCTLB', 'R0CHCN:14-12 R0BMSZ:10 R0BMEN:9 R0CHSZ:8 N3CHCN:5 N3CHSZ:4 N2CHCN:1 N2CHSZ:0')
_f('BMPNA', 'N1BMPR:13 N1BMCC:12 N1BMP:10-8 N0BMPR:5 N0BMCC:4 N0BMP:2-0')
_f('BMPNB', 'R0BMPR:5 R0BMCC:4 R0BMP:2-0')
for _n, _r in (('N0', 'PNCN0'), ('N1', 'PNCN1'), ('N2', 'PNCN2'), ('N3', 'PNCN3'), ('R0', 'PNCR')):
    _f(_r, f'{_n}PNB:15 {_n}CNSM:14 {_n}SPR:9 {_n}SCC:8 {_n}SPLT:7-5 {_n}SPCN:4-0')
_f('PLSZ', 'RBOVR:15-14 RBPLSZ:13-12 RAOVR:11-10 RAPLSZ:9-8 N3PLSZ:7-6 N2PLSZ:5-4 N1PLSZ:3-2 N0PLSZ:1-0')
_f('MPOFN', 'N3MP:14-12 N2MP:10-8 N1MP:6-4 N0MP:2-0')
_f('MPOFR', 'RBMP:6-4 RAMP:2-0')
for _n in range(4):
    _f(f'MPABN{_n}', f'N{_n}MPB:13-8 N{_n}MPA:5-0')
    _f(f'MPCDN{_n}', f'N{_n}MPD:13-8 N{_n}MPC:5-0')
for _p in 'AB':
    for _i, _pair in enumerate(('AB', 'CD', 'EF', 'GH', 'IJ', 'KL', 'MN', 'OP')):
        _f(f'MP{_pair}R{_p}', f'R{_p}MP{_pair[1]}:13-8 R{_p}MP{_pair[0]}:5-0')
for _n in range(2):
    _f(f'SCXIN{_n}', f'N{_n}SCXI:10-0')
    _f(f'SCXDN{_n}', f'N{_n}SCXD:15-8')
    _f(f'SCYIN{_n}', f'N{_n}SCYI:10-0')
    _f(f'SCYDN{_n}', f'N{_n}SCYD:15-8')
    _f(f'ZMXIN{_n}', f'N{_n}ZMXI:2-0')
    _f(f'ZMXDN{_n}', f'N{_n}ZMXD:15-8')
    _f(f'ZMYIN{_n}', f'N{_n}ZMYI:2-0')
    _f(f'ZMYDN{_n}', f'N{_n}ZMYD:15-8')
_f('SCXN2', 'N2SCX:10-0')
_f('SCYN2', 'N2SCY:10-0')
_f('SCXN3', 'N3SCX:10-0')
_f('SCYN3', 'N3SCY:10-0')
_f('ZMCTL', 'N1ZMQT:9 N1ZMHF:8 N0ZMQT:1 N0ZMHF:0')
_f('SCRCTL', 'N1LSS:13-12 N1LZMX:11 N1LSCY:10 N1LSCX:9 N1VCSC:8 N0LSS:5-4 N0LZMX:3 N0LSCY:2 N0LSCX:1 N0VCSC:0')
_f('VCSTAU', 'VCSTAH:2-0')
_f('VCSTAL', 'VCSTAW:15-1')
_f('LSTA0U', 'N0LSTAH:2-0')
_f('LSTA0L', 'N0LSTAW:15-1')
_f('LSTA1U', 'N1LSTAH:2-0')
_f('LSTA1L', 'N1LSTAW:15-1')
_f('LCTAU', 'LCCLMD:15 LCTAH:2-0')
_f('LCTAL', 'LCTAW:15-0')
_f('BKTAU', 'BKCLMD:15 BKTAH:2-0')
_f('BKTAL', 'BKTAW:15-0')
_f('RPMD', 'RPMDF:1-0')
_f('RPRCTL', 'RBKASTRE:10 RBYSTRE:9 RBXSTRE:8 RAKASTRE:2 RAYSTRE:1 RAXSTRE:0')
_f('KTCTL', 'RBKLCE:12 RBKMD:11-10 RBKDBS:9 RBKTE:8 RAKLCE:4 RAKMD:3-2 RAKDBS:1 RAKTE:0')
_f('KTAOF', 'RBKTAOS:10-8 RAKTAOS:2-0')
_f('OVPNRA', 'RAOPN:15-0')
_f('OVPNRB', 'RBOPN:15-0')
_f('RPTAU', 'RPTAH:2-0')
_f('RPTAL', 'RPTAW:15-1')
for _w in range(2):
    _f(f'WPSX{_w}', f'W{_w}SX:9-0')
    _f(f'WPSY{_w}', f'W{_w}SY:8-0')
    _f(f'WPEX{_w}', f'W{_w}EX:9-0')
    _f(f'WPEY{_w}', f'W{_w}EY:8-0')
for _r, _hi, _lo in (('WCTLA', 'N1', 'N0'), ('WCTLB', 'N3', 'N2'), ('WCTLC', 'SP', 'R0'), ('WCTLD', 'CC', 'RP')):
    _f(_r, f'{_hi}LOG:15 {_hi}SWE:13 {_hi}SWA:12 {_hi}W1E:11 {_hi}W1A:10 {_hi}W0E:9 {_hi}W0A:8 '
           f'{_lo}LOG:7 {_lo}SWE:5 {_lo}SWA:4 {_lo}W1E:3 {_lo}W1A:2 {_lo}W0E:1 {_lo}W0A:0')
_f('LWTA0U', 'W0LWE:15 W0LWTAH:2-0')
_f('LWTA0L', 'W0LWTAW:15-1')
_f('LWTA1U', 'W1LWE:15 W1LWTAH:2-0')
_f('LWTA1L', 'W1LWTAW:15-1')
_f('SPCTL', 'SPCCCS:13-12 SPCCN:10-8 SPCLMD:5 SPWINEN:4 SPTYPE:3-0')
_f('SDCTL', 'TPSDSL:8 BKSDEN:5 R0SDEN:4 N3SDEN:3 N2SDEN:2 N1SDEN:1 N0SDEN:0')
_f('CRAOFA', 'N3CAOS:14-12 N2CAOS:10-8 N1CAOS:6-4 N0CAOS:2-0')
_f('CRAOFB', 'SPCAOS:6-4 R0CAOS:2-0')
_f('LNCLEN', 'SPLCEN:5 R0LCEN:4 N3LCEN:3 N2LCEN:2 N1LCEN:1 N0LCEN:0')
_f('SFPRMD', 'R0SPRM:9-8 N3SPRM:7-6 N2SPRM:5-4 N1SPRM:3-2 N0SPRM:1-0')
_f('CCCTL', 'BOKEN:15 BOKN:14-12 EXCCEN:10 CCRTMD:9 CCMD:8 SPCCEN:6 LCCCEN:5 R0CCEN:4 N3CCEN:3 N2CCEN:2 N1CCEN:1 N0CCEN:0')
_f('SFCCMD', 'R0SCCM:9-8 N3SCCM:7-6 N2SCCM:5-4 N1SCCM:3-2 N0SCCM:1-0')
for _i, _r in enumerate(('PRISA', 'PRISB', 'PRISC', 'PRISD')):
    _f(_r, f'S{2 * _i + 1}PRIN:10-8 S{2 * _i}PRIN:2-0')
_f('PRINA', 'N1PRIN:10-8 N0PRIN:2-0')
_f('PRINB', 'N3PRIN:10-8 N2PRIN:2-0')
_f('PRIR', 'R0PRIN:2-0')
for _i, _r in enumerate(('CCRSA', 'CCRSB', 'CCRSC', 'CCRSD')):
    _f(_r, f'S{2 * _i + 1}CCRT:12-8 S{2 * _i}CCRT:4-0')
_f('CCRNA', 'N1CCRT:12-8 N0CCRT:4-0')
_f('CCRNB', 'N3CCRT:12-8 N2CCRT:4-0')
_f('CCRR', 'R0CCRT:4-0')
_f('CCRLB', 'BKCCRT:12-8 LCCCRT:4-0')
_f('CLOFEN', 'SPCOEN:6 BKCOEN:5 R0COEN:4 N3COEN:3 N2COEN:2 N1COEN:1 N0COEN:0')
_f('CLOFSL', 'SPCOSL:6 BKCOSL:5 R0COSL:4 N3COSL:3 N2COSL:2 N1COSL:1 N0COSL:0')
for _r in ('COAR', 'COAG', 'COAB', 'COBR', 'COBG', 'COBB'):
    _f(_r, f'{_r}D:8-0')


def get(state, name):
    reg, lo, w = FIELDS[name]
    return (state[reg] >> lo) & ((1 << w) - 1)


def put(state, name, v):
    reg, lo, w = FIELDS[name]
    m = ((1 << w) - 1) << lo
    state[reg] = (state[reg] & ~m) | ((v << lo) & m)


def nonzero(state):
    return {n: get(state, n) for n in FIELDS if get(state, n)}
