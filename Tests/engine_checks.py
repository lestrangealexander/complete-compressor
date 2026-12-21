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


def render(x, fs, **kw):
    """x: (n,) or (n, ch) float array. Returns the output (latency removed unless keeplatency=1) and stdout."""
    src = os.path.join(TMP, 'in.wav')
    dst = os.path.join(TMP, 'out.wav')
    sf.write(src, x.astype(np.float32), int(fs), subtype='FLOAT')
    args = [RENDER, src, dst] + [f'{k}={v}' for k, v in kw.items()]
    out = subprocess.run(args, capture_output=True, text=True, check=True).stdout
    y, _ = sf.read(dst, dtype='float64')
    return y, out


def _latency():
    _, out = render(np.zeros((64, 2)), 48000, a='off', b='off')
    return int(out.split('latency ')[1].split()[0])


LAT = _latency()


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


def _alias_worst(fs, q, settings):
    worst = -999.0
    for f0 in (4999, 9973, 14983):
        for st in settings:
            pr, gain, lvl = st[:3]
            mode = st[3] if len(st) > 3 else 0
            n = fs * 2
            t = np.arange(n) / fs
            x = vu_amp(lvl) * np.sin(2 * np.pi * f0 * t)
            y, _ = render(np.stack([x, x], 1), fs, pr=pr, gain=gain, ag=0, quality=q, mode=mode)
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
    return worst


def alias():
    print('alias: worst non-harmonic component re the tone (fastest timing, 10-20 dB of reduction, hot input,')
    print('  COMPRESS and LIMIT,')
    print('  GAIN up to 100). The most extreme case, GAIN 100 with PR 60 and +10 VU in (the amplifier asked for')
    print('  about +40 dBu, 24 dB past its +16 dBu maximum: a square wave), is listed for information; at ECO')
    print('  GAIN 100 is information only')
    ok = True
    bars = {0: -85.0, 1: -100.0, 2: -120.0}
    normal = ((100, 40, 6), (60, 70, 10), (100, 70, 14), (100, 70, 14, 1))   # the last in LIMIT
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            settings = normal + (((100, 100, 14),) if q >= 1 else ())
            worst = _alias_worst(fs, q, settings)
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', worst < bars[q], f'worst alias {worst:.1f} dB (bar {bars[q]:.0f})')
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            extreme = ((60, 100, 10), (100, 100, 14)) if q == 0 else ((60, 100, 10),)
            worst = _alias_worst(fs, q, extreme)
            print(f'  INFO  {fs} Hz {["ECO", "STD", "HQ"][q]}, GAIN 100 square-wave clipping: worst alias {worst:.1f} dB')
    return ok


def thd():
    print('thd: 1 kHz at +10 dBu out (the LA-2A\'s nominal output; UA: under 0.5 %, 0.25 % typical), no gain')
    print('  reduction and ~10 dB of it; then +16 dBu out (its maximum)')
    ok = True
    fs = 48000
    t = np.arange(fs * 3) / fs

    def measure(lvl, pr, voice, gain=30):
        x = vu_amp(lvl) * np.sin(2 * np.pi * 997 * t)
        y, out = render(np.stack([x, x], 1), fs, pr=pr, gain=gain, voice=voice, ag=0)
        seg = y[fs:2 * fs, 0]
        w = np.blackman(len(seg)); S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
        fund = S[np.argmin(np.abs(f - 997))]
        h = np.array([S[np.argmin(np.abs(f - k * 997))] / fund for k in range(2, 8)])
        outvu = 20 * np.log10(np.sqrt(np.mean(seg ** 2)) / (10 ** (-18 / 20)))
        return h, outvu

    for voice in (1, 0):
        for pr in (0, 60):
            # find the input that gives +10 dBu (+6 VU) out
            lvl = -10.0
            for _ in range(4):
                _, o = measure(lvl, pr, voice)
                lvl += 6.0 - o
            h, o = measure(lvl, pr, voice)
            thd_pct = 100 * np.sqrt(np.sum(h ** 2))
            name = f'{"reissue" if voice else "vintage"} PR {pr}: +{o + 4:.1f} dBu out'
            ok &= check(name, thd_pct < 0.5, f'THD {thd_pct:.3f} %  H2 {20 * np.log10(h[0]):.1f} dB  H3 {20 * np.log10(h[1]):.1f} dB')
        lvl = -4.0
        for _ in range(4):
            _, o = measure(lvl, 0, voice)
            lvl += 12.0 - o
        h, o = measure(lvl, 0, voice)
        print(f'  INFO  {"reissue" if voice else "vintage"} at +{o + 4:.1f} dBu out: THD {100 * np.sqrt(np.sum(h ** 2)):.2f} %')
    return ok


def clicks():
    print('clicks: settings switched during a 220 Hz tone; the largest second difference stays under 4x its steady value (UVP bar)')
    fs = 48000
    t = np.arange(fs * 4) / fs
    x = vu_amp(2) * np.sin(2 * np.pi * 220 * t)
    x2 = np.stack([x, 0.9 * x], 1)
    ok = True
    for name, base, change in (('MODE compress -> limit', {}, 'mode=1'), ('VOICE vintage -> reissue', {}, 'voice=1'),
                               ('PEAK REDUCTION 45 -> 90', {}, 'pr=90'), ('GAIN 40 -> 80', {}, 'gain=80'),
                               ('slot B OFF -> LA2A', {}, 'b=la2a'), ('slot A LA2A -> OFF', {}, 'a=off'),
                               ('quality STD -> HQ', {}, 'quality=2'), ('quality STD -> ECO', {}, 'quality=0'),
                               ('STEREO LINK -> DUAL', {}, 'stereo=1'), ('STEREO LINK -> M/S', {}, 'stereo=2'),
                               ('BYPASS on', {}, 'bypass=1'), ('MIX 100 -> 0', {}, 'mix=0'), ('AG off', {}, 'ag=0'),
                               ('DELTA on', {}, 'delta=1'), ('SC HPF off -> 200 Hz', {}, 'schpf=200')):
        y, _ = render(x2, fs, pr=45, sched=f'2.0:{change}', **base)
        d2 = np.abs(np.diff(y[:, 0], 2))
        # against the steadier of before and after (a setting can rightly add harmonics, which raise it)
        steady = max(d2[int(1.0 * fs):int(1.9 * fs)].max(), d2[int(3.0 * fs):int(3.9 * fs)].max())
        around = d2[int(1.95 * fs):int(2.6 * fs)].max()
        ratio = around / max(steady, 1e-12)
        ok &= check(name, ratio < 4.0, f'{ratio:.2f}x')
    return ok


def programme(fs, seconds, seed):
    """Music-like test material: chords, a bass line and drum hits, with loud and quiet passages every
    half second in a 2 s cycle, so the seconds auto gain learns from are like the rest (it holds what it
    learned; RELEARN is for when the music changes)."""
    rng = np.random.default_rng(seed)
    n = int(fs * seconds)
    t = np.arange(n) / fs
    y = np.zeros(n)
    for f in rng.choice([110, 146.8, 164.8, 196, 220, 261.6, 329.6, 392, 440], 5, replace=False):
        y += 0.08 * np.sin(2 * np.pi * f * t + rng.uniform(0, 6)) * (1 + 0.3 * np.sin(2 * np.pi * rng.uniform(0.1, 0.5) * t))
    y += 0.15 * np.sin(2 * np.pi * 55 * t) * (0.5 + 0.5 * np.sign(np.sin(2 * np.pi * 2 * t)))
    beat = int(fs * 0.25)
    for k in range(0, n - beat, beat):
        env = np.exp(-np.arange(beat) / (fs * (0.03 if k // beat % 2 else 0.08)))
        y[k:k + beat] += (0.4 if k // beat % 2 == 0 else 0.25) * env * rng.normal(0, 1, beat)
    sec = int(fs * 0.5)
    gains = 10 ** (np.resize([-4.0, 0.0, -8.0, 3.0], (n + sec - 1) // sec) / 20)
    y *= np.repeat(gains, sec)[:n]
    y *= vu_amp(0) / np.sqrt(2) / np.sqrt(np.mean(y ** 2))
    return np.stack([y, 0.92 * y + 0.08 * np.roll(y, 37)], 1)


def autogain():
    import pyloudnorm
    print('auto gain: integrated loudness after it settles, against the bypassed signal (bar 0.2 dB)')
    fs = 48000
    x = programme(fs, 36, 7)
    meter = pyloudnorm.Meter(fs)
    start = int(fs * 14)
    ref = meter.integrated_loudness(x[start:])
    ok = True
    worst = 0.0
    for mode in (0, 1):
        for pr in (20, 45, 70, 90):
            for gain in (20, 40, 70):
                y, out = render(x, fs, pr=pr, gain=gain, mode=mode, ag=1)
                d = meter.integrated_loudness(y[start:]) - ref
                gr = float(out.split('gr_last ')[1].split()[0])
                locked = ' ag_locked 1' in out
                worst = max(worst, abs(d))
                good = abs(d) <= 0.2 and locked
                if not good:
                    print(f'    {"LIMIT" if mode else "COMP "} PR {pr} GAIN {gain}: {d:+.2f} dB (GR now {gr:.1f} dB, locked {locked})')
                ok &= good
    return check('grid of 24 settings', ok, f'worst {worst:.2f} dB')


CHECKS = {'latency': latency, 'null': null, 'alias': alias, 'thd': thd, 'clicks': clicks, 'autogain': autogain}

if __name__ == '__main__':
    names = [a for a in sys.argv[1:] if a in CHECKS] or (list(CHECKS) if 'all' in sys.argv[1:] else ['latency', 'null'])
    allok = True
    for nm in names:
        allok &= CHECKS[nm]()
    print('ALL PASS' if allok else 'SOME CHECKS FAILED')
    sys.exit(0 if allok else 1)
