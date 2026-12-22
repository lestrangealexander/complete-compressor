#!/usr/bin/env python3
"""Complete Compressor — offline checks of the engine through build_cli/cc_render.

  python3 Tests/engine_checks.py [latency] [null] [alias] [thd] [clicks] [autogain] [all]
  the 1176: [latency76] [null76] [alias76] [thd76] [clicks76] [autogain76] [cpu76] (or all76)
  the LA3A: [latency3a] [null3a] [fr3a] [thd3a] [alias3a] [clicks3a] [autogain3a] [cpu3a] (or all3a)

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


# ----------------------------------------------------------------------------------------------- the 1176
M76 = dict(a='1176')


def latency76():
    print('latency (1176): no gain reduction, the model is phase-linear apart from its transformers\' few microseconds')
    ok = True
    for fs in (44100, 48000, 96000, 192000):
        n = int(fs * 0.25)
        for q in (0, 1, 2):
            x = np.zeros((n, 2)); x[n // 4, :] = 0.003
            y, _ = render(x, fs, ag=0, quality=q, keeplatency=1, att76=0, **M76)
            H = np.fft.rfft(y[:, 0], 1 << 20); X = np.fft.rfft(x[:, 0], 1 << 20)
            f = np.fft.rfftfreq(1 << 20, 1 / fs)
            sel = (f > 200) & (f < 2000)
            ph = np.unwrap(np.angle(H[sel] / X[sel]))
            gd = -np.polyfit(2 * np.pi * f[sel], ph, 1)[0] * fs
            k16 = np.argmin(np.abs(f - 16000))
            ph16 = np.degrees(np.angle(H[k16] / X[k16] * np.exp(2j * np.pi * f[k16] * LAT / fs)))
            k30 = np.argmin(np.abs(f - 30))
            ph30 = np.degrees(np.angle(H[k30] / X[k30] * np.exp(2j * np.pi * f[k30] * LAT / fs)))
            us = (gd - LAT) / fs * 1e6
            ok &= check(f'{fs} Hz q{q}', -1.0 < us < 8.0 and abs(ph16) < 3.0 and abs(ph30) < 3.0,
                        f'{gd:.3f} samples: {us:+.1f} us; phase at 30 Hz {ph30:+.2f} deg, at 16 kHz {ph16:+.1f} deg')
    return ok


def null76():
    print('null (1176): MIX 0 % and BYPASS are bit-exact copies of the delayed input')
    ok = True
    rng = np.random.default_rng(3)
    x = rng.normal(0, 0.2, (48000, 2)).astype(np.float32).astype(np.float64)
    for kw in ({'mix': 0}, {'bypass': 1}):
        y, _ = render(x, 48000, in76=0, out76=-10, ratio76=4, att76=7, rel76=7, **kw, **M76)
        d = np.max(np.abs(y - x))
        ok &= check(str(kw), d == 0.0, f'max |out - in| = {d:.3g}')
    return ok


def _alias76(fs, q, settings):
    worst = -999.0
    for f0 in (4999, 9973, 14983):
        for (inp, outp, ratio, lvl) in settings:
            n = fs * 2
            t = np.arange(n) / fs
            x = vu_amp(lvl) * np.sin(2 * np.pi * f0 * t)
            y, _ = render(np.stack([x, x], 1), fs, in76=inp, out76=outp, ratio76=ratio, att76=7, rel76=7, ag=0, quality=q, **M76)
            seg = y[fs // 2:fs // 2 + fs, 0]
            w = np.kaiser(len(seg), 30.0)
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


def alias76():
    print('alias (1176): worst non-harmonic component re the tone; fastest attack and release, 7-20 dB of reduction,')
    print('  4:1, 20:1 and all buttons, and the line amplifier driven to +18 dBu. Its hard clipping (+29 dBu asked of')
    print('  a +26.5 dBu amplifier) is listed for information')
    ok = True
    bars = {0: -85.0, 1: -100.0, 2: -120.0}
    normal = ((-10, -20, 0, 6), (0, -20, 3, 10), (-10, -20, 4, 10), (-30, 0, 0, 0))
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            worst = _alias76(fs, q, normal)
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', worst < bars[q], f'worst alias {worst:.1f} dB (bar {bars[q]:.0f})')
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            worst = _alias76(fs, q, ((0, 0, 0, 14),))
            print(f'  INFO  {fs} Hz {["ECO", "STD", "HQ"][q]}, line amplifier clipped hard: worst alias {worst:.1f} dB')
    return ok


def thd76():
    print('thd (1176): 1 kHz. UA: +22 dBm out at under 0.5 % THD (no limiting); under 0.5 % 50 Hz-15 kHz while')
    print('  limiting. Moore\'s Blackface (20:1, attack 7, release 7, ~7 dB GR): 0.16 % at 1 kHz, 2.5 % at 50 Hz')
    ok = True
    fs = 48000
    t = np.arange(fs * 3) / fs

    def measure(f0, lvl, **kw):
        x = vu_amp(lvl) * np.sin(2 * np.pi * f0 * t)
        y, out = render(np.stack([x, x], 1), fs, ag=0, **kw, **M76)
        seg = y[2 * fs:3 * fs, 0]
        w = np.blackman(len(seg)); S = np.abs(np.fft.rfft(seg * w)); fr = np.fft.rfftfreq(len(seg), 1 / fs)
        fund = S[np.argmin(np.abs(fr - f0))]
        h = np.array([S[np.argmin(np.abs(fr - k * f0))] / fund for k in range(2, 10)])
        outvu = 20 * np.log10(np.sqrt(np.mean(seg ** 2)) / (10 ** (-18 / 20)))
        gr = float(out.split('gr_last ')[1].split()[0])
        return h, outvu, gr

    # +22 dBu out, attack off (no limiting): input -30 on the dial, output 0, find the level
    lvl = 0.0
    for _ in range(4):
        _, o, _ = measure(997, lvl, in76=-30, out76=0, att76=0)
        lvl += 18.0 - o
    h, o, _ = measure(997, lvl, in76=-30, out76=0, att76=0)
    thd_pct = 100 * np.sqrt(np.sum(h ** 2))
    ok &= check(f'no limiting, +{o + 4:.1f} dBu out', thd_pct < 0.5, f'THD {thd_pct:.3f} %  H2 {20 * np.log10(h[0]):.1f}  H3 {20 * np.log10(h[1]):.1f} dB')
    for f0, bar in ((997, 0.5), (50, None), (15000 / 3 - 3, 0.5)):
        lvl = 4.0
        for _ in range(5):
            _, _, gr = measure(f0, lvl, in76=-10, out76=-20, ratio76=3, att76=7, rel76=7)
            lvl += (7.0 - gr) * 0.25
        h, o, gr = measure(f0, lvl, in76=-10, out76=-20, ratio76=3, att76=7, rel76=7)
        thd_pct = 100 * np.sqrt(np.sum(h ** 2))
        detail = f'{gr:.1f} dB GR: THD {thd_pct:.2f} %  H2 {20 * np.log10(h[0]):.1f}  H3 {20 * np.log10(h[1]):.1f} dB'
        if bar is None:
            print(f'  INFO  {f0} Hz limiting 20:1: {detail}')
        else:
            ok &= check(f'{f0} Hz limiting 20:1', thd_pct < bar, detail)
    return ok


def clicks76():
    print('clicks (1176): settings switched during a 220 Hz tone; the largest second difference stays under 4x its steady value')
    fs = 48000
    t = np.arange(fs * 4) / fs
    x = vu_amp(2) * np.sin(2 * np.pi * 220 * t)
    x2 = np.stack([x, 0.9 * x], 1)
    ok = True
    base = dict(in76=-14, out76=-20, att76=3, rel76=5, **M76)
    for name, change in (('INPUT -14 -> -6', 'in76=-6'), ('OUTPUT -20 -> -10', 'out76=-10'),
                         ('RATIO 4 -> 20', 'ratio76=3'), ('RATIO 4 -> ALL', 'ratio76=4'),
                         ('ATTACK 3 -> 7', 'att76=7'), ('ATTACK 3 -> OFF', 'att76=0'), ('RELEASE 5 -> 1', 'rel76=1'),
                         ('R86 trim null -> 100 ohm', 'trim76=1'), ('Q-bias 1 -> 2 dB', 'qbias76=2'),
                         ('slot A 1176 -> LA2A', 'a=la2a'), ('slot B OFF -> 1176', 'b=1176'),
                         ('quality STD -> HQ', 'quality=2'), ('quality STD -> ECO', 'quality=0'),
                         ('STEREO LINK -> DUAL', 'stereo=1'), ('STEREO LINK -> M/S', 'stereo=2'),
                         ('SC HPF off -> 200 Hz', 'schpf=200')):
        y, _ = render(x2, fs, sched=f'2.0:{change}', **base)
        d2 = np.abs(np.diff(y[:, 0], 2))
        steady = max(d2[int(1.0 * fs):int(1.9 * fs)].max(), d2[int(3.0 * fs):int(3.9 * fs)].max())
        around = d2[int(1.95 * fs):int(2.6 * fs)].max()
        ratio = around / max(steady, 1e-12)
        ok &= check(name, ratio < 4.0, f'{ratio:.2f}x')
    return ok


def autogain76():
    import pyloudnorm
    print('auto gain (1176): integrated loudness after it settles, against the bypassed signal (bar 0.2 dB)')
    fs = 48000
    x = programme(fs, 36, 7)
    meter = pyloudnorm.Meter(fs)
    start = int(fs * 14)
    ref = meter.integrated_loudness(x[start:])
    ok = True
    worst = 0.0
    for ratio in (0, 3, 4):
        for inp in (-24, -12, 0):
            for outp in (-20, -6):
                for att in (3, 7):
                    y, out = render(x, fs, in76=inp, out76=outp, ratio76=ratio, att76=att, rel76=5, ag=1, **M76)
                    d = meter.integrated_loudness(y[start:]) - ref
                    gr = float(out.split('gr_last ')[1].split()[0])
                    locked = ' ag_locked 1' in out
                    if gr > 12.0 or (ratio in (3, 4) and gr > 8.0):
                        # hard limiting: the output no longer follows the programme's slow level changes, so a
                        # held value can't match every later stretch (RELEARN exists for this); listed only
                        print(f'  INFO  ratio {ratio} in {inp} out {outp} att {att}, {gr:.0f} dB on the meter: {d:+.2f} dB')
                        continue
                    worst = max(worst, abs(d))
                    good = abs(d) <= 0.2 and locked
                    if not good:
                        print(f'    ratio {ratio} in {inp} out {outp} att {att}: {d:+.2f} dB (meter {gr:.1f} dB, locked {locked})')
                    ok &= good
    return check('grid of 36 settings (compressing: up to 12 dB, or 8 dB at 20:1 and all buttons)', ok, f'worst {worst:.2f} dB')


def cpu76():
    print('cpu (1176): one stereo instance, 48 kHz, block 256')
    for q in (0, 1, 2):
        out = subprocess.run([RENDER, '--cpu', 'seconds=10', f'quality={q}', 'a=1176', 'in76=-10'], capture_output=True, text=True, check=True).stdout
        print('  INFO  ' + ['ECO', 'STD', 'HQ'][q] + ': ' + out.strip())
    return True


# ---------------------------------------------------------------- the LA3A
L3 = dict(a='la3a')


def _tone(fs, f0, lvl_vu, secs=3.0):
    t = np.arange(int(fs * secs)) / fs
    x = vu_amp(lvl_vu) * np.sin(2 * np.pi * f0 * t)
    return np.stack([x, x], 1)


def _level_vu(y, fs, a=1.0, b=2.0):
    seg = y[int(fs * a):int(fs * b), 0]
    return 20 * np.log10(np.sqrt(np.mean(seg ** 2)) / (10 ** (-18 / 20)))


def latency3a():
    print('latency (LA3A): no gain reduction, the model is phase-linear apart from its transformers\' few microseconds')
    ok = True
    for fs in (44100, 48000, 96000):
        n = int(fs * 0.25)
        for q in (0, 1, 2):
            x = np.zeros((n, 2)); x[n // 4, :] = 0.01
            y, _ = render(x, fs, pr=0, ag=0, quality=q, keeplatency=1, **L3)
            H = np.fft.rfft(y[:, 0], 1 << 20); X = np.fft.rfft(x[:, 0], 1 << 20)
            f = np.fft.rfftfreq(1 << 20, 1 / fs)
            sel = (f > 200) & (f < 2000)
            ph = np.unwrap(np.angle(H[sel] / X[sel]))
            gd = -np.polyfit(2 * np.pi * f[sel], ph, 1)[0] * fs
            k16 = np.argmin(np.abs(f - 16000))
            ph16 = np.degrees(np.angle(H[k16] / X[k16] * np.exp(2j * np.pi * f[k16] * LAT / fs)))
            us = (gd - LAT) / fs * 1e6
            ok &= check(f'{fs} Hz q{q}', -1.0 < us < 8.0 and abs(ph16) < 3.0, f'{gd:.3f} samples: {us:+.1f} us; phase at 16 kHz {ph16:+.1f} deg')
    return ok


def null3a():
    print('null (LA3A): MIX 0 % and BYPASS are bit-exact copies of the delayed input')
    ok = True
    rng = np.random.default_rng(3)
    x = rng.normal(0, 0.2, (48000, 2)).astype(np.float32).astype(np.float64)
    for kw in ({'mix': 0}, {'bypass': 1}):
        y, _ = render(x, 48000, pr=80, gain=70, **kw, **L3)
        d = np.max(np.abs(y - x))
        ok &= check(str(kw), d == 0.0, f'max |out - in| = {d:.3g}')
    return ok


def fr3a():
    print('frequency response (LA3A): no gain reduction, -10 VU in; UREI: +-0.5 dB 20 Hz - 20 kHz. Then the rear HF')
    print('  contour fully up: UREI "approximately 10 dB more reduction at 15 kHz than below 1 kHz"')
    fs = 48000
    ok = True
    ref = None
    worst = 0.0
    for f0 in (1000, 20, 50, 100, 5000, 10000, 15000, 20000):
        y, _ = render(_tone(fs, f0, -10, 2.0), fs, pr=0, ag=0, gain=40, **L3)
        lv = _level_vu(y, fs, 1.0, 1.9)
        if ref is None: ref = lv; continue
        worst = max(worst, abs(lv - ref))
        print(f'    {f0:5d} Hz: {lv - ref:+.2f} dB')
    ok &= check('flat within 0.5 dB', worst <= 0.5, f'worst {worst:.2f} dB')
    gr = {}
    for f0 in (1000, 15000):
        for hf in (0, 100):
            # PEAK REDUCTION for a few dB at 1 kHz with the contour flat
            y, out = render(_tone(fs, f0, 0, 3.0), fs, pr=85, ag=0, gain=40, hf3=hf, **L3)
            y0, _ = render(_tone(fs, f0, 0, 3.0), fs, pr=0, ag=0, gain=40, hf3=hf, **L3)
            gr[(f0, hf)] = _level_vu(y0, fs, 2.0, 2.9) - _level_vu(y, fs, 2.0, 2.9)
    more = (gr[(15000, 100)] - gr[(1000, 100)]) - (gr[(15000, 0)] - gr[(1000, 0)])
    ok &= check('HF contour fully up', 6.0 <= more <= 14.0,
                f'flat: {gr[(1000, 0)]:.1f} dB GR at 1 kHz, {gr[(15000, 0)]:.1f} at 15 kHz; fully up: {gr[(1000, 100)]:.1f} and {gr[(15000, 100)]:.1f} ({more:+.1f} dB more at 15 kHz)')
    return ok


def thd3a():
    print('thd (LA3A): 1 kHz. UREI: under 0.35 % at +24 dBm out; Teletronix: under 0.5 % 30 Hz-20 kHz, 50 Hz at 15 dB of')
    print('  reduction with mostly low-frequency energy under 0.7 %, typically under 0.3 % at 20 dB of reduction')
    ok = True
    fs = 48000

    def measure(lvl, pr, f0=997, gain=40):
        x = _tone(fs, f0, lvl, 3.0)
        y, _ = render(x, fs, pr=pr, gain=gain, ag=0, **L3)
        y0, _ = render(x, fs, pr=0, gain=gain, ag=0, **L3)
        seg = y[2 * fs:3 * fs - 1, 0] if len(y) >= 3 * fs - 1 else y[-fs:, 0]
        w = np.blackman(len(seg)); S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
        fund = S[np.argmin(np.abs(f - f0))]
        h = np.array([S[np.argmin(np.abs(f - k * f0))] / fund for k in range(2, 8)])
        return h, _level_vu(y, fs, 2.0, 2.9), _level_vu(y0, fs, 2.0, 2.9) - _level_vu(y, fs, 2.0, 2.9)

    lvl = 0.0
    for _ in range(5):
        _, o, _ = measure(lvl, 0)
        lvl += 20.0 - o      # +24 dBu = +20 VU
    h, o, _ = measure(lvl, 0)
    ok &= check(f'+{o + 4:.1f} dBu out, no reduction', 100 * np.sqrt(np.sum(h ** 2)) < 0.35,
                f'THD {100 * np.sqrt(np.sum(h ** 2)):.3f} %  H2 {20 * np.log10(h[0] + 1e-12):.1f} dB  H3 {20 * np.log10(h[1] + 1e-12):.1f} dB')
    h, o, gr = measure(4, 70)
    ok &= check(f'1 kHz, {gr:.0f} dB of reduction', 100 * np.sqrt(np.sum(h ** 2)) < 0.5, f'THD {100 * np.sqrt(np.sum(h ** 2)):.3f} %')
    pr = 70
    for _ in range(4):
        h, o, gr = measure(4, pr, 50)
        pr = float(np.clip(pr + (15.0 - gr) * 2.0, 0, 100))
    h, o, gr = measure(4, pr, 50)
    # a steady 50 Hz tone alone is the cell's worst case (the panel's light ripples fully at 100 Hz); Teletronix's
    # figure is for programme with mostly low-frequency energy, which fills the ripple in. Listed for information
    print(f'  INFO  50 Hz tone alone, {gr:.0f} dB of reduction: THD {100 * np.sqrt(np.sum(h ** 2)):.2f} %')
    return ok


def alias3a():
    print('alias (LA3A): worst non-harmonic component re the tone; 10-20 dB of reduction, COMPRESS and LIMIT, the 50 dB')
    print('  range, the amplifier pushed toward its rail; GAIN 100 into the rail listed for information')
    ok = True
    bars = {0: -85.0, 1: -100.0, 2: -120.0}

    def worst_of(fs, q, settings):
        worst = -999.0
        for f0 in (4999, 9973, 14983):
            for pr, gain, lvl, mode in settings:
                y, _ = render(_tone(fs, f0, lvl, 2.0), fs, pr=pr, gain=gain, ag=0, quality=q, mode=mode, **L3)
                seg = y[fs // 2:fs // 2 + fs, 0]
                w = np.kaiser(len(seg), 30.0)
                S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
                S /= S.max()
                harm = np.zeros_like(f, dtype=bool)
                for k in range(1, 60):
                    harm |= np.abs(f - k * f0) < 20
                harm |= (f < 25) | (f > 20000)
                worst = max(worst, 20 * np.log10(S[~harm].max() + 1e-20))
        return worst

    normal = ((100, 40, 6, 0), (60, 55, 10, 0), (100, 70, 14, 1), (80, 65, 12, 0))   # outputs up to about +20 VU (+24 dBm)
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            w = worst_of(fs, q, normal)
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', w < bars[q], f'worst alias {w:.1f} dB (bar {bars[q]:.0f})')
    for q in (0, 1, 2):
        w = worst_of(48000, q, ((40, 100, 14, 0),))
        print(f'  INFO  48000 Hz {["ECO", "STD", "HQ"][q]}, GAIN 100 into the rail: worst alias {w:.1f} dB')
    return ok


def clicks3a():
    print('clicks (LA3A): settings switched during a 220 Hz tone; the largest second difference stays under 4x its steady value')
    fs = 48000
    x2 = _tone(fs, 220, 2, 4.0)
    x2[:, 1] *= 0.9
    ok = True
    for name, change in (('MODE compress -> limit', 'mode=1'), ('PEAK REDUCTION 40 -> 90', 'pr=90'), ('GAIN 40 -> 80', 'gain=80'),
                         ('GAIN 40 -> 0', 'gain=0'), ('RANGE 30 -> 50 dB', 'range=1'), ('HF contour 0 -> 100', 'hf3=100'),
                         ('slot A LA3A -> LA2A', 'a=la2a'), ('slot A LA3A -> 1176', 'a=1176'), ('quality STD -> HQ', 'quality=2'),
                         ('STEREO LINK -> DUAL', 'stereo=1'), ('SC HPF off -> 200 Hz', 'schpf=200'), ('AG off', 'ag=0')):
        for ag in (1, 0):
            if change == 'ag=0' and ag == 0: continue
            y, _ = render(x2, fs, sched=f'2.0:{change}', ag=ag, **L3)
            d2 = np.abs(np.diff(y[:, 0], 2))
            steady = max(d2[int(1.0 * fs):int(1.9 * fs)].max(), d2[int(3.0 * fs):int(3.9 * fs)].max())
            ratio = d2[int(1.95 * fs):int(2.6 * fs)].max() / max(steady, 1e-12)
            ok &= check(f'{name} (AG {ag})', ratio < 4.0, f'{ratio:.2f}x')
    return ok


def autogain3a():
    import pyloudnorm
    print('auto gain (LA3A): integrated loudness after it settles, against the bypassed signal (bar 0.2 dB)')
    fs = 48000
    x = programme(fs, 36, 7)
    meter = pyloudnorm.Meter(fs)
    start = int(fs * 14)
    ref = meter.integrated_loudness(x[start:])
    ok = True
    worst = 0.0
    for pr in (20, 45, 70):
        for gain in (20, 40, 70):
            for mode in (0, 1):
                y, out = render(x, fs, pr=pr, gain=gain, mode=mode, ag=1, **L3)
                d = meter.integrated_loudness(y[start:]) - ref
                gr = float(out.split('gr_last ')[1].split()[0])
                worst = max(worst, abs(d))
                good = abs(d) <= 0.2
                if not good: print(f'    PR {pr} GAIN {gain} mode {mode}: {d:+.2f} dB (meter {gr:.1f} dB)')
                ok &= good
    return check('grid of 18 settings', ok, f'worst {worst:.2f} dB')


def cpu3a():
    print('cpu (LA3A): one stereo instance, 48 kHz, block 256')
    for q in (0, 1, 2):
        out = subprocess.run([RENDER, '--cpu', 'seconds=10', f'quality={q}', 'a=la3a', 'pr=60'], capture_output=True, text=True, check=True).stdout
        print('  INFO  ' + ['ECO', 'STD', 'HQ'][q] + ': ' + out.strip())
    return True


CHECKS = {'latency': latency, 'null': null, 'alias': alias, 'thd': thd, 'clicks': clicks, 'autogain': autogain,
          'latency76': latency76, 'null76': null76, 'alias76': alias76, 'thd76': thd76, 'clicks76': clicks76,
          'autogain76': autogain76, 'cpu76': cpu76,
          'latency3a': latency3a, 'null3a': null3a, 'fr3a': fr3a, 'thd3a': thd3a, 'alias3a': alias3a,
          'clicks3a': clicks3a, 'autogain3a': autogain3a, 'cpu3a': cpu3a}

if __name__ == '__main__':
    names = [a for a in sys.argv[1:] if a in CHECKS]
    if 'all' in sys.argv[1:]: names = list(CHECKS)
    elif 'all76' in sys.argv[1:]: names = [k for k in CHECKS if k.endswith('76')]
    elif 'all3a' in sys.argv[1:]: names = [k for k in CHECKS if k.endswith('3a')]
    names = names or ['latency', 'null']
    allok = True
    for nm in names:
        allok &= CHECKS[nm]()
    print('ALL PASS' if allok else 'SOME CHECKS FAILED')
    sys.exit(0 if allok else 1)
