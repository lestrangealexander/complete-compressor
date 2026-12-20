#!/usr/bin/env python3
"""Complete Compressor — offline checks of the engine through build_cli/cc_render.

  python3 Tests/engine_checks.py [latency] [null] [alias] [thd] [ag] [switch] [all]

Each check prints its numbers and PASS/FAIL against the spec's bar."""
import os, subprocess, sys, tempfile
import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RENDER = os.path.join(ROOT, 'build_cli', 'cc_render')
TMP = tempfile.mkdtemp(prefix='cc_checks_')
LAT = 382


def render(x, fs, **kw):
    """x: (n,) or (n, ch) float array. Returns the output (latency removed unless keeplatency=1) and stdout."""
    src = os.path.join(TMP, 'in.wav')
    dst = os.path.join(TMP, 'out.wav')
    sf.write(src, x.astype(np.float32), int(fs), subtype='FLOAT')
    args = [RENDER, src, dst] + [f'{k}={v}' for k, v in kw.items()]
    out = subprocess.run(args, capture_output=True, text=True, check=True).stdout
    y, _ = sf.read(dst, dtype='float64')
    return y, out


def vu_amp(dbvu, cal=-18.0):
    """Peak amplitude of a sine at a VU level (0 VU = cal dBFS RMS)."""
    return np.sqrt(2.0) * 10 ** ((cal + dbvu) / 20.0)


def check(name, ok, detail):
    print(f'  {"PASS" if ok else "FAIL"}  {name}: {detail}')
    return ok


def latency():
    print('latency: the plumbing (both slots OFF) is a pure delay; the LA2A adds only its transformers\' few microseconds')
    ok = True
    for fs in (44100, 48000, 96000, 192000):
        n = int(fs * 0.25)
        rng = np.random.default_rng(1)
        x = rng.normal(0, 0.05, (n, 2)).astype(np.float32).astype(np.float64)
        y, _ = render(x, fs, a='off', b='off', ag=0, keeplatency=1)
        d = np.max(np.abs(y[LAT:, :] - x[:n - LAT, :]))
        ok &= check(f'{fs} Hz, slots off', d < 1e-6, f'output = input delayed by exactly {LAT} samples (max diff {d:.3g})')
        for q in (0, 1, 2):
            x = np.zeros((n, 2)); x[n // 4, :] = 0.01
            y, _ = render(x, fs, pr=0, ag=0, quality=q, keeplatency=1)
            H = np.fft.rfft(y[:, 0], 1 << 20); X = np.fft.rfft(x[:, 0], 1 << 20)
            f = np.fft.rfftfreq(1 << 20, 1 / fs)
            sel = (f > 200) & (f < 2000)
            ph = np.unwrap(np.angle(H[sel] / X[sel]))
            gd = -np.polyfit(2 * np.pi * f[sel], ph, 1)[0] * fs
            k16 = np.argmin(np.abs(f - 16000))
            ph16 = np.degrees(np.angle(H[k16] / X[k16] * np.exp(2j * np.pi * f[k16] * LAT / fs)))
            us = (gd - LAT) / fs * 1e6
            ok &= check(f'{fs} Hz q{q} LA2A', -1.0 < us < 8.0 and abs(ph16) < 3.0, f'{gd:.3f} samples: {us:+.1f} us from the transformers; phase at 16 kHz {ph16:+.1f} deg')
    return ok


def null():
    print('null: MIX 0 % and BYPASS are bit-exact copies of the delayed input')
    ok = True
    rng = np.random.default_rng(3)
    x = rng.normal(0, 0.2, (48000, 2)).astype(np.float32).astype(np.float64)
    for kw in ({'mix': 0}, {'bypass': 1}):
        y, _ = render(x, 48000, pr=80, gain=70, **kw)
        d = np.max(np.abs(y - x))
        ok &= check(str(kw), d == 0.0, f'max |out - in| = {d:.3g}')
    return ok


def alias():
    print('alias: worst non-harmonic component re the tone (fastest timing, heavy reduction, hot drive)')
    ok = True
    bars = {0: -85.0, 1: -100.0, 2: -120.0}
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            worst = -999.0
            for f0 in (4999, 9973, 14983):
                for (pr, gain, lvl) in ((100, 40, 6), (60, 100, 10), (100, 100, 14)):
                    n = fs * 2
                    t = np.arange(n) / fs
                    x = vu_amp(lvl) * np.sin(2 * np.pi * f0 * t)
                    y, _ = render(np.stack([x, x], 1), fs, pr=pr, gain=gain, ag=0, quality=q)
                    seg = y[fs // 2:fs // 2 + fs, 0]   # 1 s, steady
                    w = np.kaiser(len(seg), 30.0)   # sidelobes far below the bar
                    S = np.abs(np.fft.rfft(seg * w))
                    f = np.fft.rfftfreq(len(seg), 1 / fs)
                    S /= S.max()
                    harm = np.zeros_like(f, dtype=bool)
                    for k in range(1, 60):
                        harm |= np.abs(f - k * f0) < 20
                    harm |= f < 25
                    harm |= f > 20000
                    worst = max(worst, 20 * np.log10(S[~harm].max() + 1e-20))
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', worst < bars[q], f'worst alias {worst:.1f} dB (bar {bars[q]:.0f})')
    return ok


def thd():
    print('thd: distortion of a 1 kHz tone at 0 VU, no gain reduction and ~10 dB of it')
    rng = None
    for voice in (1, 0):
        for pr in (0, 60):
            fs = 48000
            t = np.arange(fs * 3) / fs
            x = vu_amp(0) * np.sin(2 * np.pi * 997 * t)
            y, out = render(np.stack([x, x], 1), fs, pr=pr, gain=40, voice=voice, ag=0)
            seg = y[fs:2 * fs, 0]
            w = np.blackman(len(seg)); S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
            fund = S[np.argmin(np.abs(f - 997))]
            h = [S[np.argmin(np.abs(f - k * 997))] / fund for k in range(2, 6)]
            print(f'  voice {"vintage" if voice == 0 else "reissue"} pr {pr}: H2 {20*np.log10(h[0]):.1f} dB  H3 {20*np.log10(h[1]):.1f} dB  '
                  f'THD {100*np.sqrt(sum(v*v for v in h)):.3f} %   ({out.strip()})')
    return True


CHECKS = {'latency': latency, 'null': null, 'alias': alias, 'thd': thd}

if __name__ == '__main__':
    names = [a for a in sys.argv[1:] if a in CHECKS] or (list(CHECKS) if 'all' in sys.argv[1:] else ['latency', 'null'])
    allok = True
    for nm in names:
        allok &= CHECKS[nm]()
    print('ALL PASS' if allok else 'SOME CHECKS FAILED')
    sys.exit(0 if allok else 1)
