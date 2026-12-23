#!/usr/bin/env python3
"""How closely do the 1176's two sidechain outputs (Q8's emitter, n55; Q10's emitter, n64) match, with real
part tolerances? AC gain at 1 kHz from the ratio tap (p22) to each output, the rectifier side reverse-biased.
  python3 study_halves.py            nominal, one-at-a-time sensitivities, Monte Carlo"""
import sys, re, numpy as np, subprocess, tempfile, os

BASE = {
    'R36': 1e6, 'R37': 470e3, 'R38': 47e3, 'R39': 4.7e3, 'R41': 270, 'R40': 2.4e3, 'R46': 47e3,
    'R42': 182e3, 'R43': 38.3e3, 'R48': 7.68e3, 'R49': 2.4e3, 'R50': 180, 'R47': 44.2e3, 'R51': 4.7e3,
    'R52': 47e3, 'R53': 47e3,
}
PREC = {'R42', 'R43', 'R47', 'R48'}   # E96 values: 1 % parts
BF = {'Q7': 400, 'Q8': 400, 'Q9': 400, 'Q10': 400}


def net(R, bf):
    m = ''.join(f'.model Q{k} NPN(Is=20.3f Xti=3 Eg=1.11 Vaf=100 Bf={bf[k]} Ne=1.5 Ise=0 Ikf=0.2 Xtb=1.5 Br=4 Nc=2 Isc=0 Ikr=0 Rc=1 Cjc=6p Mjc=.3 Vjc=.75 Fc=.5 Cje=8p Mje=.33 Vje=.75 Tr=10n Tf=400p Itf=1 Vtf=2 Xtf=3 Rb=10)\n' for k in bf)
    return f"""* sidechain halves
VPOS pos 0 DC 30
Vin p22 0 DC 0 AC 1
C17 p22 n30 1u
R36 n30 n43 {R['R36']}
R37 n30 0 {R['R37']}
Q7 n43 n30 n46 QQ7
R38 n43 n52 {R['R38']}
R39 n46 n48 {R['R39']}
R41 n48 0 {R['R41']}
R40 n48 n55 {R['R40']}
R46 n46 n64 {R['R46']}
Q8 pos n43 n55 QQ8
C20 n55 n50 6.8u
R42 n55 n57 {R['R42']}
R43 n57 n59 {R['R43']}
Q9 n61 n57 n60 QQ9
R48 n60 n59 {R['R48']}
R49 n59 n64 {R['R49']}
R50 n59 0 {R['R50']}
R47 n61 n52 {R['R47']}
Q10 pos n61 n64 QQ10
C19 n64 n67 6.8u
R51 n52 pos {R['R51']}
C18 n52 0 47u
R52 p21 n67 {R['R52']}
R53 p21 n50 {R['R53']}
Vp21 p21 0 DC -3
{m}
.control
op
print v(n55) v(n64) v(n43) v(n61)
ac lin 1 1000 1000
print vm(n55) vm(n64) vp(n55) vp(n64)
.endc
.end
"""


def run(R, bf):
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, 'c.cir'); open(f, 'w').write(net(R, bf))
        out = subprocess.run(['ngspice', '-b', f], capture_output=True, text=True, cwd=d).stdout
    vals = {}
    for k in ('v(n55)', 'v(n64)', 'v(n43)', 'v(n61)', 'vm(n55)', 'vm(n64)', 'vp(n55)', 'vp(n64)'):
        m = re.findall(re.escape(k) + r'\s*=\s*([-0-9.eE+]+)', out)
        vals[k] = float(m[-1]) if m else float('nan')
    return vals


if __name__ == '__main__':
    v = run(BASE, BF)
    print(f'nominal: DC n55 {v["v(n55)"]:.2f} V, n64 {v["v(n64)"]:.2f} V;  g8 {v["vm(n55)"]:.3f}  g10 {v["vm(n64)"]:.3f}  '
          f'ratio {v["vm(n64)"] / v["vm(n55)"]:.4f}  phase diff {v["vp(n64)"] - v["vp(n55)"]:.2f} rad')
    r0 = v['vm(n64)'] / v['vm(n55)']
    print('one at a time (resistor +5 %, or 1 % for the E96 parts; hFE 400 -> 150):')
    for k in BASE:
        R = dict(BASE); tol = 0.01 if k in PREC else 0.05; R[k] *= 1 + tol
        w = run(R, BF)
        print(f'  {k} +{tol * 100:.0f} %: g8 {w["vm(n55)"]:.3f} g10 {w["vm(n64)"]:.3f}  ratio {w["vm(n64)"] / w["vm(n55)"] / r0 - 1:+.2%}')
    for k in BF:
        b = dict(BF); b[k] = 150
        w = run(BASE, b)
        print(f'  {k} hFE 150: g8 {w["vm(n55)"]:.3f} g10 {w["vm(n64)"]:.3f}  ratio {w["vm(n64)"] / w["vm(n55)"] / r0 - 1:+.2%}')
    if len(sys.argv) > 1:
        n = int(sys.argv[1]); tol5 = float(sys.argv[2]) if len(sys.argv) > 2 else 0.05
        rng = np.random.default_rng(1)
        rs = []
        for i in range(n):
            R = {k: v0 * (1 + rng.uniform(-1, 1) * (0.01 if k in PREC else tol5)) for k, v0 in BASE.items()}
            b = {k: float(np.exp(rng.uniform(np.log(100), np.log(400)))) for k in BF}
            w = run(R, b)
            rs.append(w['vm(n64)'] / w['vm(n55)'])
        rs = np.array(rs)
        print(f'Monte Carlo {n}: g10/g8 mean {rs.mean():.4f} sd {rs.std():.4f}; 5-95 % {np.percentile(rs, 5):.4f} .. {np.percentile(rs, 95):.4f}; '
              f'min {rs.min():.4f} max {rs.max():.4f}')
