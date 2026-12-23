#!/usr/bin/env python3
"""The 1176 against Austin Moore's measured Blackface (PhD thesis, Huddersfield 2017), through the whole plug-in
as Plugin Doctor sees it: cc_render at 48 kHz, STD, linked stereo, auto gain off, OUTPUT -20.

Each row finds the INPUT dial setting that gives the target reduction on the GR meter (signal at line level, as
on the bench), then measures SMPTE IMD (60 Hz + 7 kHz, 4:1; the 7 kHz carrier's AM, demodulated, rms re its
mean) or THD with H2/H3.

  python3 Tools/1176/moore.py [--bin path/to/cc_render] [--rows imd,thd,ref] [key=value ...]
  CC76="g8=9.7,g10=8.3" python3 Tools/1176/moore.py --bin build_exp/cc_render   (experiment build only)
"""
import os, sys, subprocess, tempfile
import numpy as np
import soundfile as sf
from concurrent.futures import ProcessPoolExecutor
from scipy.signal import butter, sosfiltfilt, hilbert
# INPUT offset for the same drive (-22 from v1.2 on; set IN76_SHIFT=0 for older builds)
D76 = float(os.environ.get('IN76_SHIFT', '-22'))

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FS = 48000
BLOCK = 256
BIN = os.path.join(ROOT, 'build_cli', 'cc_render')
EXTRA = {}

# (label, kind, ratio76, attack, release, target GR, measured)
ROWS = [
    ('IMD 4:1 A1 R7', 'imd', 0, 1, 7, 7.0, 2.52),
    ('IMD 4:1 A3 R7', 'imd', 0, 3, 7, 7.0, 2.20),
    ('IMD 4:1 A7 R7', 'imd', 0, 7, 7, 7.0, 2.10),
    ('IMD 4:1 A3 R5', 'imd', 0, 3, 5, 7.0, 0.52),
    ('IMD 20:1 A7 R7', 'imd', 3, 7, 7, 7.0, 2.88),
    ('IMD ALL A7 R7', 'imd', 4, 7, 7, 7.0, 18.5),
    ('THD 1k 20:1 A7 R7', 'thd1k', 3, 7, 7, 7.0, 0.16),
    ('THD 50 20:1 A7 R7', 'thd50', 3, 7, 7, 7.0, 2.5),
    ('THD 100 4:1 A3 R7 (UAD ref)', 'thd100', 0, 3, 7, 11.0, 2.3),
]
MEAS_H = {'thd1k': (-58, -58), 'thd100': (-35, -37)}


def vu_amp(dbu):
    """Peak amplitude of a sine at a level in dBu (0 VU = +4 dBu = -18 dBFS RMS)."""
    return np.sqrt(2.0) * 10 ** ((dbu - 4.0 - 18.0) / 20.0)


def signal(kind, secs):
    t = np.arange(int(secs * FS)) / FS
    if kind == 'imd':
        a = vu_amp(4.0) * 0.8
        return a * np.sin(2 * np.pi * 60 * t) + a / 4 * np.sin(2 * np.pi * 7000 * t)
    f0 = {'thd1k': 997.0, 'thd50': 50.0, 'thd100': 100.0}[kind]
    return vu_amp(4.0) * np.sin(2 * np.pi * f0 * t)


def render(x, d, **kw):
    src, dst, gro = os.path.join(d, 'i.wav'), os.path.join(d, 'o.wav'), os.path.join(d, 'gr.f32')
    sf.write(src, np.stack([x, x], 1).astype(np.float32), FS, subtype='FLOAT')
    args = dict(a='1176', out76=-20, ag=0, quality=1, block=BLOCK, grout=gro)
    args.update(EXTRA)
    args.update(kw)
    subprocess.run([BIN, src, dst] + [f'{k}={v}' for k, v in args.items()], capture_output=True, text=True, check=True)
    y, _ = sf.read(dst, dtype='float64')
    return y[:, 0], np.fromfile(gro, np.float32)


def meter(gr, a, b):
    i0, i1 = int(a * FS / BLOCK), int(b * FS / BLOCK)
    return float(np.mean(gr[i0:i1]))


def imd(seg):
    seg = seg - np.mean(seg)
    bp = sosfiltfilt(butter(4, [5000, 9000], 'bandpass', fs=FS, output='sos'), seg)
    env = np.abs(hilbert(bp))[int(0.1 * FS):-int(0.1 * FS)]
    lp = sosfiltfilt(butter(4, 2000, 'lowpass', fs=FS, output='sos'), env - np.mean(env))
    return 100 * np.sqrt(np.mean(lp ** 2)) / np.mean(env)


def thd(seg, f0, nh=10):
    seg = seg - np.mean(seg)
    w = np.blackman(len(seg)); S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / FS)
    a = [S[np.argmin(np.abs(f - k * f0))] for k in range(1, nh + 1)]
    return 100 * np.sqrt(sum(v * v for v in a[1:])) / a[0], 20 * np.log10(a[1] / a[0]), 20 * np.log10(a[2] / a[0])


def measure(row):
    label, kind, ratio, att, rel, target, meas = row
    secs = 4.0
    with tempfile.TemporaryDirectory() as d:
        kw = dict(ratio76=ratio, att76=att, rel76=rel)
        # secant on the INPUT dial (dB) for the target meter reading
        dial, grs = [-10.0 + D76, -4.0 + D76], []
        for dv in dial:
            _, gr = render(signal(kind, secs), d, in76=dv, **kw)
            grs.append(meter(gr, 3.0, 3.9))
        for _ in range(4):
            if abs(grs[-1] - target) < 0.1:
                break
            s = (grs[-1] - grs[-2]) / (dial[-1] - dial[-2]) if dial[-1] != dial[-2] else 0.8
            s = max(s, 0.2)
            dv = min(0.0, max(-62.0, dial[-1] + (target - grs[-1]) / s))
            _, gr = render(signal(kind, secs), d, in76=dv, **kw)
            dial.append(dv); grs.append(meter(gr, 3.0, 3.9))
        best = int(np.argmin(np.abs(np.array(grs) - target)))
        dv = dial[best]
        y, gr = render(signal(kind, secs), d, in76=dv, **kw)
        g = meter(gr, 3.0, 3.9)
        seg = y[int(3.0 * FS):int(4.0 * FS)]
        if kind == 'imd':
            return label, dict(v=imd(seg), gr=g, dial=dv)
        f0 = {'thd1k': 997.0, 'thd50': 50.0, 'thd100': 100.0}[kind]
        t, h2, h3 = thd(seg, f0)
        return label, dict(v=t, h2=h2, h3=h3, gr=g, dial=dv)


def run(rows=None):
    rows = rows or ROWS
    with ProcessPoolExecutor(2) as ex:
        return dict(ex.map(measure, rows))


if __name__ == '__main__':
    args = sys.argv[1:]
    sel = None
    while args and args[0].startswith('--'):
        if args[0] == '--bin': BIN = os.path.abspath(args[1]); args = args[2:]
        elif args[0] == '--rows': sel = args[1].split(','); args = args[2:]
        else: break
    for a in args:
        k, v = a.split('='); EXTRA[k] = v
    rows = [r for r in ROWS if sel is None or any(r[1].startswith(s) for s in sel)]
    res = run(rows)
    print(f'CC76={os.environ.get("CC76", "")}')
    for r in rows:
        m = res[r[0]]
        hs = f'  H2 {m["h2"]:6.1f} H3 {m["h3"]:6.1f}' if 'h2' in m else ' ' * 22
        mh = MEAS_H.get(r[1])
        ms = f'  ({mh[0]}, {mh[1]})' if mh else ''
        print(f'{r[0]:30s} {m["v"]:7.3f} %{hs}   measured {r[6]:6.2f}{ms}   GR {m["gr"]:5.2f} dB at INPUT {m["dial"]:6.2f}')
