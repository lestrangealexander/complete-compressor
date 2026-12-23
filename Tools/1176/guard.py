#!/usr/bin/env python3
"""What must not move when the 1176's distortion is tuned: every ratio's static curve (1 kHz, output level against
input level, settled), and tone bursts (1 kHz, 0 dBu -> +18 dBu for 1 s -> 0 dBu, INPUT -20) read from the
output's envelope: the reduction during the attack, through the burst, and on release out to 4 s.

  python3 Tools/1176/guard.py [--bin cc_render] save base.json      measure and save
  python3 Tools/1176/guard.py [--bin cc_render] cmp base.json       measure and compare (dB differences)
"""
import os, sys, json, subprocess, tempfile
import numpy as np
import soundfile as sf
from concurrent.futures import ProcessPoolExecutor
from scipy.signal import hilbert, butter, sosfiltfilt
# INPUT offset for the same drive (-22 from v1.2 on; set IN76_SHIFT=0 for older builds)
D76 = float(os.environ.get('IN76_SHIFT', '-22'))

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FS = 48000
BIN = os.path.join(ROOT, 'build_cli', 'cc_render')
LEVELS = [-12.5, -10, -7.5, -5, -2.5, 0, 2.5, 5, 7.5, 10, 12.5, 15, 17.5, 20]
RATIOS = [0, 1, 2, 3, 4]
BURSTS = [(1, 7), (3, 7), (7, 7), (3, 1), (3, 4), (7, 1)]
T_ATT = [0.0005, 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.3, 0.6, 0.99]
T_REL = [0.01, 0.03, 0.05, 0.1, 0.2, 0.3, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0, 3.5, 4.0]


def amp(dbu): return np.sqrt(2.0) * 10 ** ((dbu - 22.0) / 20.0)


def render(x, d, **kw):
    src, dst = os.path.join(d, 'i.wav'), os.path.join(d, 'o.wav')
    sf.write(src, np.stack([x, x], 1).astype(np.float32), FS, subtype='FLOAT')
    args = dict(a='1176', out76=-20, ag=0, quality=1)
    args.update(kw)
    subprocess.run([BIN, src, dst] + [f'{k}={v}' for k, v in args.items()], capture_output=True, text=True, check=True)
    y, _ = sf.read(dst, dtype='float64')
    return y[:, 0]


def static_point(job):
    ratio, lvl = job
    t = np.arange(int(3.5 * FS)) / FS
    with tempfile.TemporaryDirectory() as d:
        y = render(amp(lvl) * np.sin(2 * np.pi * 997 * t), d, in76=-10 + D76, ratio76=ratio, att76=3, rel76=7)
    seg = y[int(3.0 * FS):]
    return 20 * np.log10(np.sqrt(np.mean(seg ** 2)) * np.sqrt(2) / amp(0.0))


def burst(job):
    """The reduction through a burst, averaged over four phases of the tone where the burst starts (the two
    rectifier halves take alternate peaks, so a single phase would favour one of them)."""
    att, rel = job
    n0, n1, n2 = int(1.5 * FS), int(1.0 * FS), int(4.2 * FS)
    t = np.arange(n0 + n1 + n2) / FS
    a = np.full(t.shape, amp(0.0)); a[n0:n0 + n1] = amp(18.0)
    ga, gr_ = [], []
    for ph in (0.0, 0.5 * np.pi, np.pi, 1.5 * np.pi):
        with tempfile.TemporaryDirectory() as d:
            y = render(a * np.sin(2 * np.pi * 997 * (t - t[n0]) + ph), d, in76=-20 + D76, ratio76=0, att76=att, rel76=rel)
        env = np.abs(hilbert(y))
        env = sosfiltfilt(butter(2, 3000, fs=FS, output='sos'), env)
        g = env / a
        g0 = np.median(g[int(1.0 * FS):int(1.4 * FS)])
        gr = -20 * np.log10(np.maximum(g, 1e-9) / g0)
        ga.append([float(gr[n0 + int(s * FS)]) for s in T_ATT]); gr_.append([float(gr[n0 + n1 + int(s * FS)]) for s in T_REL])
    return list(np.mean(ga, 0)), list(np.mean(gr_, 0))


def measure():
    with ProcessPoolExecutor(2) as ex:
        st = list(ex.map(static_point, [(r, l) for r in RATIOS for l in LEVELS]))
        bu = list(ex.map(burst, BURSTS))
    res = {'static': {str(r): st[i * len(LEVELS):(i + 1) * len(LEVELS)] for i, r in enumerate(RATIOS)},
           'burst': {f'A{a}R{r}': {'att': bu[i][0], 'rel': bu[i][1]} for i, (a, r) in enumerate(BURSTS)}}
    return res


if __name__ == '__main__':
    args = sys.argv[1:]
    if args and args[0] == '--bin': BIN = os.path.abspath(args[1]); args = args[2:]
    res = measure()
    if args[0] == 'save':
        json.dump(res, open(args[1], 'w'), indent=1)
        print('saved', args[1])
    else:
        base = json.load(open(args[1]))
        names = ['4:1', '8:1', '12:1', '20:1', 'ALL']
        worst = 0.0
        for i, r in enumerate(RATIOS):
            d = np.array(res['static'][str(r)]) - np.array(base['static'][str(r)])
            worst = max(worst, np.max(np.abs(d)))
            print(f'static {names[i]:4s} out (dB) re base: ' + ' '.join(f'{v:+.2f}' for v in d))
        print(f'  worst static difference {worst:.2f} dB  (levels {LEVELS[0]}..{LEVELS[-1]} dBu at INPUT -10)')
        wa = wr = 0.0
        for k in res['burst']:
            da = np.array(res['burst'][k]['att']) - np.array(base['burst'][k]['att'])
            dr = np.array(res['burst'][k]['rel']) - np.array(base['burst'][k]['rel'])
            wa = max(wa, np.max(np.abs(da))); wr = max(wr, np.max(np.abs(dr)))
            print(f'burst {k}: attack GR ' + ' '.join(f'{v:5.2f}' for v in res['burst'][k]['att']))
            print(f'           re base  ' + ' '.join(f'{v:+5.2f}' for v in da))
            print(f'        release GR ' + ' '.join(f'{v:5.2f}' for v in res['burst'][k]['rel']))
            print(f'           re base  ' + ' '.join(f'{v:+5.2f}' for v in dr))
        print(f'  worst burst difference: attack {wa:.2f} dB, release {wr:.2f} dB')
        print('  attack times (s):', T_ATT)
        print('  release times (s):', T_REL)
