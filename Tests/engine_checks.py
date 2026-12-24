#!/usr/bin/env python3
"""Complete Compressor — offline checks of the engine through build_cli/cc_render.

  python3 Tests/engine_checks.py [latency] [null] [alias] [thd] [clicks] [autogain] [all]
  the 1176: [latency76] [null76] [alias76] [thd76] [clicks76] [autogain76] [cpu76] (or all76)
  the LA3A: [latency3a] [null3a] [fr3a] [thd3a] [alias3a] [clicks3a] [autogain3a] [cpu3a] (or all3a)
  the TG: [latencytg] [nulltg] [frtg] [thdtg] [statictg] [timetg] [aliastg] [clickstg] [autogaintg] [cputg] (or alltg)
  the 670: [latencyfc] [nullfc] [frfc] [staticfc] [timefc] [aliasfc] [clicksfc] [autogainfc] [cpufc] (or allfc)
  the 33609: [latencynv] [nullnv] [frnv] [staticnv] [thdnv] [aliasnv] [clicksnv] [autogainnv] [cpunv] (or allnv)
  CLEAN: [latencycl] [nullcl] [frcl] [staticcl] [thdcl] [aliascl] [clickscl] [autogaincl] [cpucl] (or allcl)

Each check prints its numbers and PASS/FAIL against the spec's bar."""
import os, subprocess, sys, tempfile
import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RENDER = os.path.join(ROOT, 'build_cli', 'cc_render')
TMP = tempfile.mkdtemp(prefix='cc_checks_')
import atexit, shutil
atexit.register(shutil.rmtree, TMP, True)   # each render's files run to tens of MB: leave nothing behind


def render(x, fs, **kw):
    """x: (n,) or (n, ch) float array. Returns the output (latency removed unless keeplatency=1) and stdout."""
    src = os.path.join(TMP, 'in.wav')
    dst = os.path.join(TMP, 'out.wav')
    sf.write(src, x.astype(np.float32), int(fs), subtype='FLOAT')
    args = [RENDER, src, dst] + [f'{k}={v}' for k, v in kw.items()]
    out = subprocess.run(args, capture_output=True, text=True, check=True).stdout
    y, _ = sf.read(dst, dtype='float64')
    return y, out


_LATS = {}


def latat(fs):
    """The plug-in's latency at a rate (446 samples plus 2 x 5 ms of CLEAN's look-ahead, so it varies with the rate)."""
    if fs not in _LATS:
        _, out = render(np.zeros((64, 2)), fs, a='off', b='off')
        _LATS[fs] = int(out.split('latency ')[1].split()[0])
    return _LATS[fs]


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
        d = np.max(np.abs(y[latat(fs):, :] - x[:n - latat(fs), :]))
        ok &= check(f'{fs} Hz, slots off', d < 1e-6, f'output = input delayed by exactly {latat(fs)} samples (max diff {d:.3g})')
        for q in (0, 1, 2):
            x = np.zeros((n, 2)); x[n // 4, :] = 0.01
            y, _ = render(x, fs, pr=0, ag=0, quality=q, keeplatency=1)
            H = np.fft.rfft(y[:, 0], 1 << 20); X = np.fft.rfft(x[:, 0], 1 << 20)
            f = np.fft.rfftfreq(1 << 20, 1 / fs)
            sel = (f > 200) & (f < 2000)
            ph = np.unwrap(np.angle(H[sel] / X[sel]))
            gd = -np.polyfit(2 * np.pi * f[sel], ph, 1)[0] * fs
            k16 = np.argmin(np.abs(f - 16000))
            ph16 = np.degrees(np.angle(H[k16] / X[k16] * np.exp(2j * np.pi * f[k16] * latat(fs) / fs)))
            us = (gd - latat(fs)) / fs * 1e6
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


def alias_tones(fs):
    """The alias checks' tones: 16 per rate, log-spaced from 1 to 19.5 kHz, the two rates' sets interleaved, each
    held 3 s and read over its last second, once the slow units have settled (v1.3.3; until then 5, 10 and
    15 kHz read from 0.5 s, which missed worse cases between and above them)."""
    k = np.arange(16) + (0.5 if fs == 44100 else 0.0)
    return [int(v) | 1 for v in 1000.0 * 19.5 ** (k / 15.5)]


# The bars hold for tones up to 18 kHz (the owner's choice, v1.3.3: above that music has little energy); tones above
# are measured and reported. The owner also chose to keep the 1176's ECO as cheap as it is and to leave the 1176 at HQ
# and the 670 at STD as they are: for those the bars hold to 15 kHz (above: -75 dB at ECO and -117 at HQ for the 1176 on
# a hot 16 kHz tone at 44.1 kHz; -98 for the 670 on some tones above 15 kHz)
ALIAS_TOP = 18000.0
ALIAS_TOP_FOR = {('1176', 0): 15000.0, ('1176', 2): 15000.0, ('670', 1): 15000.0}
_ALIAS_CTX = {'model': None, 'above': -999.0}


def _alias_take(worst, v, f0, q):
    if f0 <= ALIAS_TOP_FOR.get((_ALIAS_CTX['model'], q), ALIAS_TOP):
        return max(worst, v)
    _ALIAS_CTX['above'] = max(_ALIAS_CTX['above'], v)
    return worst


def _alias_note(q):
    top = ALIAS_TOP_FOR.get((_ALIAS_CTX['model'], q), ALIAS_TOP)
    a, _ALIAS_CTX['above'] = _ALIAS_CTX['above'], -999.0
    return f'; tones to {top / 1000:g} kHz (above: {a:.1f})' if a > -999.0 else f'; tones to {top / 1000:g} kHz'


def _alias_worst(fs, q, settings):
    worst = -999.0
    for f0 in alias_tones(fs):
        for st in settings:
            pr, gain, lvl = st[:3]
            mode = st[3] if len(st) > 3 else 0
            n = fs * 3
            t = np.arange(n) / fs
            x = vu_amp(lvl) * np.sin(2 * np.pi * f0 * t)
            y, _ = render(np.stack([x, x], 1), fs, pr=pr2a(pr), gain=gain, ag=0, quality=q, mode=mode)
            seg = y[2 * fs:3 * fs, 0]   # 1 s, settled
            w = np.kaiser(len(seg), 30.0)   # sidelobes far below the bar
            S = np.abs(np.fft.rfft(seg * w))
            f = np.fft.rfftfreq(len(seg), 1 / fs)
            S /= S.max()
            harm = np.zeros_like(f, dtype=bool)
            for k in range(1, 60):
                harm |= np.abs(f - k * f0) < 20
            harm |= f < 25
            harm |= f > 20000
            worst = _alias_take(worst, 20 * np.log10(S[~harm].max() + 1e-20), f0, q)
    return worst


def alias():
    _ALIAS_CTX['model'], _ALIAS_CTX['above'] = 'la2a', -999.0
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
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', worst < bars[q], f'worst alias {worst:.1f} dB (bar {bars[q]:.0f}){_alias_note(q)}')
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            extreme = ((60, 100, 10), (100, 100, 14)) if q == 0 else ((60, 100, 10),)
            worst = _alias_worst(fs, q, extreme)
            print(f'  INFO  {fs} Hz {["ECO", "STD", "HQ"][q]}, GAIN 100 square-wave clipping: worst alias {worst:.1f} dB{_alias_note(q)}')
    return ok


def thd():
    print('thd: 1 kHz at +10 dBu out (the LA-2A\'s nominal output; UA: under 0.5 %, 0.25 % typical), no gain')
    print('  reduction and ~10 dB of it; then +16 dBu out (its maximum)')
    ok = True
    fs = 48000
    t = np.arange(fs * 3) / fs

    def measure(lvl, pr, voice, gain=30):
        x = vu_amp(lvl) * np.sin(2 * np.pi * 997 * t)
        y, out = render(np.stack([x, x], 1), fs, pr=pr2a(pr), gain=gain, voice=voice, ag=0)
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
                               ('PEAK REDUCTION 45 -> 90', {}, f'pr={pr2a(90)}'), ('GAIN 40 -> 80', {}, 'gain=80'),
                               ('slot B OFF -> LA2A', {}, 'b=la2a'), ('slot A LA2A -> OFF', {}, 'a=off'),
                               ('quality STD -> HQ', {}, 'quality=2'), ('quality STD -> ECO', {}, 'quality=0'),
                               ('STEREO LINK -> DUAL', {}, 'stereo=1'), ('STEREO LINK -> M/S', {}, 'stereo=2'),
                               ('BYPASS on', {}, 'bypass=1'), ('MIX 100 -> 0', {}, 'mix=0'), ('AG off', {}, 'ag=0'),
                               ('DELTA on', {}, 'delta=1'), ('SC HPF off -> 200 Hz', {}, 'schpf=200')):
        y, _ = render(x2, fs, pr=pr2a(45), sched=f'2.0:{change}', **base)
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
                y, out = render(x, fs, pr=pr2a(pr), gain=gain, mode=mode, ag=1)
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
# The LA2A's PEAK REDUCTION for a given sidechain drive: v1.2 raised the sidechain 12.1 dB (Teletronix: compression
# from about -30 dBm at full PEAK REDUCTION), so the checks turn PR down along its taper to keep their operating points.
D2A, PR_TAPER = 12.1, 138.480
def pr2a(pr):
    t = (PR_TAPER ** (pr / 100.0) - 1.0) / (PR_TAPER - 1.0) / 10 ** (D2A / 20.0)
    return round(100.0 * np.log(1.0 + t * (PR_TAPER - 1.0)) / np.log(PR_TAPER), 2)


M76 = dict(a='1176')
# The 1176's INPUT (dB of attenuation) for a given drive: v1.2 moved 22 dB of gain ahead of the compressor
# (UREI's -32 dBm threshold), so every operating point below sits 22 dB further down the dial than before.
D76 = -22.0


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
            ph16 = np.degrees(np.angle(H[k16] / X[k16] * np.exp(2j * np.pi * f[k16] * latat(fs) / fs)))
            k30 = np.argmin(np.abs(f - 30))
            ph30 = np.degrees(np.angle(H[k30] / X[k30] * np.exp(2j * np.pi * f[k30] * latat(fs) / fs)))
            us = (gd - latat(fs)) / fs * 1e6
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
    for f0 in alias_tones(fs):
        for (inp, outp, ratio, lvl) in settings:
            n = fs * 3
            t = np.arange(n) / fs
            x = vu_amp(lvl) * np.sin(2 * np.pi * f0 * t)
            y, _ = render(np.stack([x, x], 1), fs, in76=inp + D76, out76=outp, ratio76=ratio, att76=7, rel76=7, ag=0, quality=q, **M76)
            seg = y[2 * fs:3 * fs, 0]
            w = np.kaiser(len(seg), 30.0)
            S = np.abs(np.fft.rfft(seg * w))
            f = np.fft.rfftfreq(len(seg), 1 / fs)
            S /= S.max()
            harm = np.zeros_like(f, dtype=bool)
            for k in range(1, 60):
                harm |= np.abs(f - k * f0) < 20
            harm |= f < 25
            harm |= f > 20000
            worst = _alias_take(worst, 20 * np.log10(S[~harm].max() + 1e-20), f0, q)
    return worst


def alias76():
    _ALIAS_CTX['model'], _ALIAS_CTX['above'] = '1176', -999.0
    print('alias (1176): worst non-harmonic component re the tone; fastest attack and release, 7-20 dB of reduction,')
    print('  4:1, 20:1 and all buttons, and the line amplifier driven to +18 dBu. Its hard clipping (+29 dBu asked of')
    print('  a +26.5 dBu amplifier) is listed for information')
    ok = True
    bars = {0: -85.0, 1: -100.0, 2: -120.0}
    normal = ((-10, -20, 0, 6), (0, -20, 3, 10), (-10, -20, 4, 10), (-30, 0, 0, 0))
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            worst = _alias76(fs, q, normal)
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', worst < bars[q], f'worst alias {worst:.1f} dB (bar {bars[q]:.0f}){_alias_note(q)}')
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            worst = _alias76(fs, q, ((0, 0, 0, 14),))
            print(f'  INFO  {fs} Hz {["ECO", "STD", "HQ"][q]}, line amplifier clipped hard: worst alias {worst:.1f} dB{_alias_note(q)}')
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
            _, _, gr = measure(f0, lvl, in76=-10 + D76, out76=-20, ratio76=3, att76=7, rel76=7)
            lvl += (7.0 - gr) * 0.25
        h, o, gr = measure(f0, lvl, in76=-10 + D76, out76=-20, ratio76=3, att76=7, rel76=7)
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
    base = dict(in76=-14 + D76, out76=-20, att76=3, rel76=5, **M76)
    for name, change in (('INPUT -36 -> -28', f'in76={-6 + D76:g}'), ('OUTPUT -20 -> -10', 'out76=-10'),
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


AG_SEEDS = (3, 5, 7, 11, 13, 17)


def _ag76_one(job):
    """One setting on one programme: loudness after auto gain settles, against the bypassed signal."""
    import pyloudnorm
    seed, ratio, inp, outp, att = job
    fs = 48000
    x = programme(fs, 36, seed)
    meter = pyloudnorm.Meter(fs)
    start = int(fs * 14)
    d = tempfile.mkdtemp(prefix='cc_ag_', dir=TMP)
    src, dst = os.path.join(d, 'in.wav'), os.path.join(d, 'out.wav')
    sf.write(src, x.astype(np.float32), fs, subtype='FLOAT')
    args = [RENDER, src, dst] + [f'{k}={v}' for k, v in dict(in76=inp + D76, out76=outp, ratio76=ratio, att76=att, rel76=5, ag=1, **M76).items()]
    out = subprocess.run(args, capture_output=True, text=True, check=True).stdout
    y, _ = sf.read(dst, dtype='float64')
    shutil.rmtree(d, True)
    return (meter.integrated_loudness(y[start:]) - meter.integrated_loudness(x[start:]),
            float(out.split('gr_last ')[1].split()[0]), ' ag_locked 1' in out)


def autogain76():
    from concurrent.futures import ProcessPoolExecutor
    print('auto gain (1176): integrated loudness after it settles, against the bypassed signal, on six programmes')
    print('  (different chords, bass, drums and level changes); each setting\'s error is the rms over the six (bar 0.2 dB)')
    grid = [(ratio, inp, outp, att) for ratio in (0, 3, 4) for inp in (-24, -12, 0) for outp in (-20, -6) for att in (3, 7)]
    jobs = [(seed,) + g for g in grid for seed in AG_SEEDS]
    with ProcessPoolExecutor(max(1, min(4, os.cpu_count() or 1))) as ex:
        res = list(ex.map(_ag76_one, jobs))
    ok = True
    worst = 0.0
    n = len(AG_SEEDS)
    for i, (ratio, inp, outp, att) in enumerate(grid):
        r = res[i * n:(i + 1) * n]
        d = np.array([v[0] for v in r])
        gr = float(np.mean([v[1] for v in r]))
        locked = all(v[2] for v in r)
        rms = float(np.sqrt(np.mean(d ** 2)))
        if gr > 12.0 or (ratio in (3, 4) and gr > 8.0):
            # hard limiting: the output no longer follows the programme's slow level changes, so a held value
            # can't match every later stretch (RELEARN exists for this); listed only
            print(f'  INFO  ratio {ratio} in {inp} out {outp} att {att}, {gr:.0f} dB on the meter: rms {rms:.2f} dB')
            continue
        worst = max(worst, rms)
        good = rms <= 0.2 and locked
        if not good:
            print(f'    ratio {ratio} in {inp} out {outp} att {att}: rms {rms:.2f} dB (' + ' '.join(f'{v:+.2f}' for v in d) +
                  f'; meter {gr:.1f} dB, locked {locked})')
        ok &= good
    return check('grid of 36 settings x 6 programmes (compressing: up to 12 dB, or 8 dB at 20:1 and all buttons)', ok, f'worst rms {worst:.2f} dB')


def cpu76():
    print('cpu (1176): one stereo instance, 48 kHz, block 256')
    for q in (0, 1, 2):
        out = subprocess.run([RENDER, '--cpu', 'seconds=10', f'quality={q}', 'a=1176', f'in76={-10 + D76:g}'], capture_output=True, text=True, check=True).stdout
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
            ph16 = np.degrees(np.angle(H[k16] / X[k16] * np.exp(2j * np.pi * f[k16] * latat(fs) / fs)))
            us = (gd - latat(fs)) / fs * 1e6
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
    _ALIAS_CTX['model'], _ALIAS_CTX['above'] = 'la3a', -999.0
    print('alias (LA3A): worst non-harmonic component re the tone; 10-20 dB of reduction, COMPRESS and LIMIT, the 50 dB')
    print('  range, the amplifier pushed toward its rail; GAIN 100 into the rail listed for information')
    ok = True
    bars = {0: -85.0, 1: -100.0, 2: -120.0}

    def worst_of(fs, q, settings):
        worst = -999.0
        for f0 in alias_tones(fs):
            for pr, gain, lvl, mode in settings:
                y, _ = render(_tone(fs, f0, lvl, 3.0), fs, pr=pr, gain=gain, ag=0, quality=q, mode=mode, **L3)
                seg = y[2 * fs:3 * fs, 0]
                w = np.kaiser(len(seg), 30.0)
                S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
                S /= S.max()
                harm = np.zeros_like(f, dtype=bool)
                for k in range(1, 60):
                    harm |= np.abs(f - k * f0) < 20
                harm |= (f < 25) | (f > 20000)
                worst = _alias_take(worst, 20 * np.log10(S[~harm].max() + 1e-20), f0, q)
        return worst

    normal = ((100, 40, 6, 0), (60, 55, 10, 0), (100, 70, 14, 1), (80, 65, 12, 0))   # outputs up to about +20 VU (+24 dBm)
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            w = worst_of(fs, q, normal)
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', w < bars[q], f'worst alias {w:.1f} dB (bar {bars[q]:.0f}){_alias_note(q)}')
    for q in (0, 1, 2):
        w = worst_of(48000, q, ((40, 100, 14, 0),))
        print(f'  INFO  48000 Hz {["ECO", "STD", "HQ"][q]}, GAIN 100 into the rail: worst alias {w:.1f} dB{_alias_note(q)}')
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


# ---------------------------------------------------------------- the TG
TG = dict(a='tg')


def latencytg():
    print('latency (TG): no gain reduction, the model is phase-linear (its filters are linear-phase FIRs)')
    ok = True
    for fs in (44100, 48000, 96000):
        n = int(fs * 0.25)
        for q in (0, 1, 2):
            x = np.zeros((n, 2)); x[n // 4, :] = 0.01
            y, _ = render(x, fs, thdtg=1, ag=0, quality=q, keeplatency=1, **TG)
            H = np.fft.rfft(y[:, 0], 1 << 20); X = np.fft.rfft(x[:, 0], 1 << 20)
            f = np.fft.rfftfreq(1 << 20, 1 / fs)
            sel = (f > 200) & (f < 2000)
            ph = np.unwrap(np.angle(H[sel] / X[sel]))
            gd = -np.polyfit(2 * np.pi * f[sel], ph, 1)[0] * fs
            k16 = np.argmin(np.abs(f - 16000))
            ph16 = np.degrees(np.angle(H[k16] / X[k16] * np.exp(2j * np.pi * f[k16] * latat(fs) / fs)))
            us = (gd - latat(fs)) / fs * 1e6
            ok &= check(f'{fs} Hz q{q}', -1.0 < us < 2.0 and abs(ph16) < 1.0, f'{gd:.3f} samples: {us:+.2f} us; phase at 16 kHz {ph16:+.2f} deg')
    return ok


def nulltg():
    print('null (TG): MIX 0 % and BYPASS are bit-exact copies of the delayed input')
    ok = True
    rng = np.random.default_rng(3)
    x = rng.normal(0, 0.2, (48000, 2)).astype(np.float32).astype(np.float64)
    for kw in ({'mix': 0}, {'bypass': 1}):
        y, _ = render(x, 48000, intg=21, **kw, **TG)
        d = np.max(np.abs(y - x))
        ok &= check(str(kw), d == 0.0, f'max |out - in| = {d:.3g}')
    return ok


def frtg():
    print('frequency response (TG): no gain reduction (THD on), -20 VU in; EMI\'s board is flat by design (its pad\'s lift')
    print('  offsets the amplifiers\' top), Chandler gives no figure: +-0.5 dB 20 Hz - 20 kHz')
    fs = 48000
    ref = None
    worst = 0.0
    for f0 in (1000, 20, 50, 100, 5000, 10000, 15000, 20000):
        y, _ = render(_tone(fs, f0, -20, 2.0), fs, thdtg=1, ag=0, **TG)
        lv = _level_vu(y, fs, 1.0, 1.9)
        if ref is None: ref = lv; continue
        worst = max(worst, abs(lv - ref))
        print(f'    {f0:5d} Hz: {lv - ref:+.2f} dB')
    return check('flat within 0.5 dB', worst <= 0.5, f'worst {worst:.2f} dB')


def _thd_of(y, fs, f0, a=2.0, b=3.0, nh=12):
    seg = y[int(a * fs):int(b * fs) - 1, 0]
    w = np.blackman(len(seg)); S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
    fund = S[np.argmin(np.abs(f - f0))]
    h = np.array([S[np.argmin(np.abs(f - k * f0))] / fund for k in range(2, nh + 1) if k * f0 < fs / 2])
    return 100 * np.sqrt(np.sum(h ** 2)), h


def thdtg():
    print('thd (TG): Chandler, THD mode: about 2 % at unity (0 dBu) with INPUT full, around 5 % at +4-5 dB; the INPUT dial\'s')
    print('  ".04 %" mark at 7 (position 13). EMI: limiting, under 0.2 % in the normal range at 1 kHz, about 0.5 % in the')
    print('  8 dB overload margin')
    fs = 48000
    ok = True
    y, _ = render(_tone(fs, 1000, -4, 3.0), fs, intg=21, thdtg=1, ag=0, **TG)
    d, _ = _thd_of(y, fs, 1000)
    ok &= check('THD mode, 0 dBu, INPUT full, LOW', 1.7 <= d <= 2.3, f'THD {d:.2f} %')
    for lv in (0.0, 0.5):
        y, _ = render(_tone(fs, 1000, lv, 3.0), fs, intg=21, thdtg=1, ag=0, **TG)
        d, _ = _thd_of(y, fs, 1000)
        print(f'  INFO  THD mode, +{lv + 4:.1f} dBu: THD {d:.2f} % (Chandler: around 5 %)')
    y, _ = render(_tone(fs, 1000, -4, 3.0), fs, intg=13, thdtg=1, ag=0, **TG)
    d, _ = _thd_of(y, fs, 1000)
    ok &= check('THD mode, 0 dBu, INPUT 13 (the dial\'s 7)', 0.025 <= d <= 0.06, f'THD {d:.3f} %')
    worst = 0.0
    for lv in (-10, -6, -2, 2, 6):
        y, out = render(_tone(fs, 1000, lv, 3.0), fs, intg=21, reltg=10, ag=0, **TG)
        d, _ = _thd_of(y, fs, 1000)
        gr = float(out.split('gr_last ')[1].split()[0])
        print(f'    LIMIT, {lv + 4:+d} dBu in, {gr:.1f} dB of limiting: THD {d:.3f} %')
        if gr < 20.0: worst = max(worst, d)
    ok &= check('LIMIT, normal range (release 250 ms)', worst < 0.25, f'worst {worst:.3f} %')
    y, out = render(_tone(fs, 1000, 10, 3.0), fs, intg=21, reltg=6, ag=0, **TG)
    d, _ = _thd_of(y, fs, 1000)
    gr = float(out.split('gr_last ')[1].split()[0])
    print(f'  INFO  LIMIT, {gr:.1f} dB (the overload margin), release 100 ms: THD {d:.2f} %')
    return ok


def statictg():
    print('static (TG): LIMIT holds the output within 2.5 dB over 20 dB of limiting; COMP 1 is EMI\'s 2:1 COMPRESS: its slope')
    print('  falls toward 2:1 as the reduction grows, and past 20 dB (the overload region) it limits, as EMI says it does')
    fs = 48000
    ok = True

    def curve(mode, levels):
        res = []
        for lv in levels:
            y, out = render(_tone(fs, 1000, lv, 6.0), fs, intg=21, modetg=mode, reltg=10, ag=0, **TG)
            res.append((lv, _level_vu(y, fs, 5.0, 5.9), float(out.split('gr_last ')[1].split()[0])))
        return res

    lim = curve(2, (-6, 4, 14))
    rise = lim[-1][1] - lim[0][1]
    for lv, o, g in lim: print(f'    LIMIT {lv + 4:+d} dBu in: {o + 4:+.2f} dBu out, {g:.1f} dB')
    ok &= check('LIMIT', rise < 2.5 and lim[-1][2] > 15.0, f'output rises {rise:.2f} dB while the reduction goes {lim[0][2]:.1f} -> {lim[-1][2]:.1f} dB')
    comp = curve(0, (-14, -6, 2, 10))
    for lv, o, g in comp: print(f'    COMP 1 {lv + 4:+d} dBu in: {o + 4:+.2f} dBu out, {g:.1f} dB')
    s1 = 8.0 / (comp[1][1] - comp[0][1]); s2 = 8.0 / (comp[2][1] - comp[1][1]); s3 = 8.0 / (comp[3][1] - comp[2][1])
    ok &= check('COMP 1', 2.0 <= s2 <= s1 <= 4.5 and s3 > s2, f'slope {s1:.2f}:1, {s2:.2f}:1, then {s3:.2f}:1 in the overload region')
    return ok


def timetg():
    print('time (TG): a 10 dB step into LIMIT and back; the detector\'s RC times are Chandler\'s tables, inside a feedback loop')
    fs = 48000
    ok = True
    for att, rel, mode in ((2, 10, 2), (2, 18, 2), (6, 10, 0)):
        x = _tone(fs, 1000, -10, 6.0)
        x[int(2 * fs):int(4 * fs)] *= 10 ** (10 / 20)
        y, _ = render(x, fs, intg=21, atttg=att, reltg=rel, modetg=mode, ag=0, **TG)
        env = np.sqrt(np.convolve(y[:, 0] ** 2, np.ones(48) / 48, 'same'))
        def t_to(a, frac, rising):
            seg = env[int(a * fs):]
            target0, target1 = seg[0], env[int((a + 1.9) * fs)]
            thr = target0 + frac * (target1 - target0)
            idx = np.argmax(seg <= thr) if rising else np.argmax(seg >= thr)
            return idx / fs * 1000
        pk = 20 * np.log10(env[int(2 * fs):int(2.2 * fs)].max() / env[int(3.8 * fs)])
        a90 = t_to(2.0 + 0.001, 0.9, True)
        r50 = t_to(4.0 + 0.001, 0.5, False)
        m = ['COMP 1', 'COMP 2', 'LIMIT'][mode]
        print(f'  INFO  {m} attack {att} ({tgAttack[mode][att - 1]} ms), release {rel} ({tgRelease[mode][rel - 1]} ms): overshoot {pk:.1f} dB, settles 90 % in {a90:.1f} ms, recovers half in {r50:.0f} ms')
    return ok


tgAttack = [[28, 47, 68, 100, 125, 210, 285, 350, 425, 495, 570], [10, 16, 24, 36, 50, 75, 100, 125, 150, 175, 200],
            [5, 8, 12, 18, 25, 37, 50, 62, 75, 87, 100]]
tgRelease = [[60, 125, 250, 375, 425, 545, 700, 850, 1000, 1200, 1600, 2000, 2250, 2500, 2800, 3500, 4250, 5000, 7100, 8500, 10000],
             [20, 50, 100, 130, 150, 200, 250, 300, 400, 500, 600, 700, 800, 900, 1000, 1250, 1500, 2000, 2500, 3000, 4000],
             [10, 25, 50, 65, 75, 100, 125, 150, 200, 250, 300, 350, 400, 450, 500, 625, 750, 1000, 1250, 1500, 2000]]


def aliastg():
    _ALIAS_CTX['model'], _ALIAS_CTX['above'] = 'tg', -999.0
    print('alias (TG): worst non-harmonic component re the tone; 5-15 dB of limiting or compression, outputs under the')
    print('  line amplifier\'s swing; THD mode driven hard listed for information')
    ok = True
    bars = {0: -85.0, 1: -100.0, 2: -120.0}

    def worst_of(fs, q, settings):
        worst = -999.0
        for f0 in alias_tones(fs):
            for intg, lvl, mode, thd, outtg in settings:
                y, _ = render(_tone(fs, f0, lvl, 3.0), fs, intg=intg, modetg=mode, thdtg=thd, outtg=outtg, ag=0, quality=q, **TG)
                seg = y[2 * fs:3 * fs, 0]
                w = np.kaiser(len(seg), 30.0)
                S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
                S /= S.max()
                harm = np.zeros_like(f, dtype=bool)
                for k in range(1, 60):
                    harm |= np.abs(f - k * f0) < 20
                harm |= (f < 25) | (f > 20000)
                worst = _alias_take(worst, 20 * np.log10(S[~harm].max() + 1e-20), f0, q)
        return worst

    normal = ((21, 0, 2, 0, 0), (17, 4, 2, 0, 6), (21, 4, 0, 0, 0), (19, 6, 1, 0, 0))
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            w = worst_of(fs, q, normal)
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', w < bars[q], f'worst alias {w:.1f} dB (bar {bars[q]:.0f}){_alias_note(q)}')
    for q in (0, 1, 2):
        w = worst_of(48000, q, ((21, -4, 2, 1, -10),))
        print(f'  INFO  48000 Hz {["ECO", "STD", "HQ"][q]}, THD mode at 2 %: worst alias {w:.1f} dB{_alias_note(q)}')
    return ok


def clickstg():
    print('clicks (TG): settings switched during a 220 Hz tone; the largest second difference stays under 4x its steady value')
    fs = 48000
    x2 = _tone(fs, 220, 2, 4.0)
    x2[:, 1] *= 0.9
    ok = True
    for name, change in (('INPUT 15 -> 21', 'intg=21'), ('INPUT 15 -> 1', 'intg=1'), ('OUTPUT 0 -> +10', 'outtg=10'),
                         ('OUTPUT 0 -> -10', 'outtg=-10'), ('ATTACK 2 -> 11', 'atttg=11'), ('RELEASE 10 -> 1', 'reltg=1'),
                         ('MODE LIMIT -> COMP 1', 'modetg=0'), ('THD on', 'thdtg=1'), ('LOW -> HIGH', 'hightg=1'),
                         ('slot A TG -> LA2A', 'a=la2a'), ('slot A TG -> 1176', 'a=1176'), ('quality STD -> HQ', 'quality=2'),
                         ('STEREO LINK -> DUAL', 'stereo=1'), ('SC HPF off -> 200 Hz', 'schpf=200'), ('AG off', 'ag=0')):
        for ag in (1, 0):
            if change == 'ag=0' and ag == 0: continue
            y, _ = render(x2, fs, sched=f'2.0:{change}', ag=ag, **TG)
            d2 = np.abs(np.diff(y[:, 0], 2))
            steady = max(d2[int(1.0 * fs):int(1.9 * fs)].max(), d2[int(3.0 * fs):int(3.9 * fs)].max())
            ratio = d2[int(1.95 * fs):int(2.6 * fs)].max() / max(steady, 1e-12)
            ok &= check(f'{name} (AG {ag})', ratio < 4.0, f'{ratio:.2f}x')
    return ok


def autogaintg():
    import pyloudnorm
    print('auto gain (TG): integrated loudness after it settles, against the bypassed signal (bar 0.2 dB)')
    fs = 48000
    x = programme(fs, 36, 7)
    meter = pyloudnorm.Meter(fs)
    start = int(fs * 14)
    ref = meter.integrated_loudness(x[start:])
    ok = True
    worst = 0.0
    for intg in (13, 17, 21):
        for mode in (0, 1, 2):
            for thd in (0, 1):
                if thd and mode != 2: continue
                y, out = render(x, fs, intg=intg, modetg=mode, thdtg=thd, ag=1, **TG)
                d = meter.integrated_loudness(y[start:]) - ref
                gr = float(out.split('gr_last ')[1].split()[0])
                worst = max(worst, abs(d))
                good = abs(d) <= 0.2
                if not good: print(f'    INPUT {intg} mode {mode} THD {thd}: {d:+.2f} dB (meter {gr:.1f} dB)')
                ok &= good
    return check('grid of 12 settings', ok, f'worst {worst:.2f} dB')


def cputg():
    print('cpu (TG): one stereo instance, 48 kHz, block 256')
    for q in (0, 1, 2):
        out = subprocess.run([RENDER, '--cpu', 'seconds=10', f'quality={q}', 'a=tg', 'intg=19'], capture_output=True, text=True, check=True).stdout
        print('  INFO  ' + ['ECO', 'STD', 'HQ'][q] + ': ' + out.strip())
    return True


# ---------------------------------------------------------------- the 670 and the 33609
F6 = dict(a='670')
N3 = dict(a='33609')


def _latency_of(model, quiet, usMax=2.0):
    ok = True
    for fs in (44100, 48000, 96000):
        n = int(fs * 0.25)
        for q in (0, 1, 2):
            x = np.zeros((n, 2)); x[n // 4, :] = 0.01
            y, _ = render(x, fs, ag=0, quality=q, keeplatency=1, **quiet, **model)
            H = np.fft.rfft(y[:, 0], 1 << 20); X = np.fft.rfft(x[:, 0], 1 << 20)
            f = np.fft.rfftfreq(1 << 20, 1 / fs)
            sel = (f > 200) & (f < 2000)
            ph = np.unwrap(np.angle(H[sel] / X[sel]))
            gd = -np.polyfit(2 * np.pi * f[sel], ph, 1)[0] * fs
            k16 = np.argmin(np.abs(f - 16000))
            ph16 = np.degrees(np.angle(H[k16] / X[k16] * np.exp(2j * np.pi * f[k16] * latat(fs) / fs)))
            us = (gd - latat(fs)) / fs * 1e6
            ok &= check(f'{fs} Hz q{q}', -1.0 < us < usMax and abs(ph16) < 1.0, f'{gd:.3f} samples: {us:+.2f} us; phase at 16 kHz {ph16:+.2f} deg')
    return ok


def _null_of(model):
    ok = True
    rng = np.random.default_rng(3)
    x = rng.normal(0, 0.2, (48000, 2)).astype(np.float32).astype(np.float64)
    for kw in ({'mix': 0}, {'bypass': 1}):
        y, _ = render(x, 48000, **kw, **model)
        d = np.max(np.abs(y - x))
        ok &= check(str(kw), d == 0.0, f'max |out - in| = {d:.3g}')
    return ok


def _fr_of(model, quiet, bands, bar):
    fs = 48000
    ref = None
    ok = True
    for f0 in (1000,) + tuple(f for f in (20, 30, 40, 50, 100, 5000, 10000, 15000, 20000)):
        y, _ = render(_tone(fs, f0, -20, 3.0 if f0 < 50 else 2.0), fs, ag=0, **quiet, **model)
        lv = _level_vu(y, fs, 1.5, 2.9) if f0 < 50 else _level_vu(y, fs, 1.0, 1.9)
        if ref is None: ref = lv; continue
        inside = bands[0] <= f0 <= bands[1]
        good = abs(lv - ref) <= bar or not inside
        ok &= good
        print(f'    {f0:5d} Hz: {lv - ref:+.2f} dB{"" if inside else "  (outside the spec band)"}')
    return check(f'within {bar} dB, {bands[0]} Hz - {bands[1]} Hz', ok, 'see above')


def _alias_of(model, settings, label):
    _ALIAS_CTX['model'], _ALIAS_CTX['above'] = str(model.get('a')), -999.0
    ok = True
    bars = {0: -85.0, 1: -100.0, 2: -120.0}
    for fs in (44100, 48000):
        for q in (0, 1, 2):
            worst = -999.0
            for f0 in alias_tones(fs):
                for lvl, kw in settings:
                    y, _ = render(_tone(fs, f0, lvl, 3.0), fs, ag=0, quality=q, **kw, **model)
                    seg = y[2 * fs:3 * fs, 0]
                    w = np.kaiser(len(seg), 30.0)
                    S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
                    S /= S.max()
                    harm = np.zeros_like(f, dtype=bool)
                    for k in range(1, 60):
                        harm |= np.abs(f - k * f0) < 20
                    harm |= (f < 25) | (f > 20000)
                    worst = _alias_take(worst, 20 * np.log10(S[~harm].max() + 1e-20), f0, q)
            ok &= check(f'{fs} Hz {["ECO", "STD", "HQ"][q]}', worst < bars[q], f'worst alias {worst:.1f} dB (bar {bars[q]:.0f}){_alias_note(q)} {label}')
    return ok


def _clicks_of(model, changes, base):
    fs = 48000
    x2 = _tone(fs, 220, 2, 4.0)
    x2[:, 1] *= 0.9
    ok = True
    for name, change in changes:
        for ag in (1, 0):
            if change == 'ag=0' and ag == 0: continue
            y, _ = render(x2, fs, sched=f'2.0:{change}', ag=ag, **base, **model)
            d2 = np.abs(np.diff(y[:, 0], 2))
            steady = max(d2[int(1.0 * fs):int(1.9 * fs)].max(), d2[int(3.0 * fs):int(3.9 * fs)].max())
            ratio = d2[int(1.95 * fs):int(2.6 * fs)].max() / max(steady, 1e-12)
            ok &= check(f'{name} (AG {ag})', ratio < 4.0, f'{ratio:.2f}x')
    return ok


def _autogain_of(model, grid):
    import pyloudnorm
    fs = 48000
    x = programme(fs, 36, 7)
    meter = pyloudnorm.Meter(fs)
    start = int(fs * 14)
    ref = meter.integrated_loudness(x[start:])
    ok = True
    worst = 0.0
    for kw in grid:
        y, out = render(x, fs, ag=1, **kw, **model)
        d = meter.integrated_loudness(y[start:]) - ref
        gr = float(out.split('gr_last ')[1].split()[0])
        worst = max(worst, abs(d))
        good = abs(d) <= 0.2
        if not good: print(f'    {kw}: {d:+.2f} dB (meter {gr:.1f} dB)')
        ok &= good
    return check(f'grid of {len(grid)} settings', ok, f'worst {worst:.2f} dB')


def _cpu_of(args):
    for q in (0, 1, 2):
        out = subprocess.run([RENDER, '--cpu', 'seconds=10', f'quality={q}'] + args, capture_output=True, text=True, check=True).stdout
        print('  INFO  ' + ['ECO', 'STD', 'HQ'][q] + ': ' + out.strip())
    return True


def _dbm_vu(dbm): return dbm - 4.0     # 0 VU = +4 dBu


def latencyfc():
    print('latency (670): no limiting (THRESHOLD 0): phase-linear but for C101 and T102\'s inductance, which are inside the')
    print('  push-pull stage\'s solution (its distortion and thump depend on them): under 4 us of group delay at 200 Hz - 2 kHz')
    return _latency_of(F6, dict(thr670=0), 4.0)


def nullfc():
    print('null (670): MIX 0 % and BYPASS are bit-exact copies of the delayed input')
    return _null_of(F6)


def frfc():
    print('frequency response (670): no limiting, -20 VU in; Fairchild: 40 Hz - 15 kHz +-1 dB')
    return _fr_of(F6, dict(thr670=0), (40, 15000), 1.0)


def staticfc():
    print('static (670): Fairchild\'s INPUT vs OUTPUT curve 3 (THRESHOLD full, factory DC THRESHOLD, unity gain): +-1.5 dB')
    fs = 48000
    ok = True
    for dbm, target in ((0, 0.0), (5, 3.6), (10, 4.6), (15, 5.3), (20, 5.9), (25, 6.0)):
        y, out = render(_tone(fs, 1000, _dbm_vu(dbm), 2.5), fs, ag=0, thr670=10, in670=11, tc670=3, **F6)
        o = _level_vu(y, fs, 1.5, 2.4) + 4.0
        ok &= check(f'in {dbm:+d} dBm', abs(o - target) <= 1.5, f'out {o:+.2f} dBm (manual {target:+.1f})')
    return ok


def timefc():
    print('time (670): recovery from about 10 dB of limiting to within 1 dB, against the manual (0.3, 0.8, 2, 5 s): +-50 %')
    fs = 48000
    ok = True
    for tc, spec in ((1, 0.3), (2, 0.8), (3, 2.0), (4, 5.0)):
        n = int(fs * 12)
        t = np.arange(n) / fs
        a = np.where((t > 1.0) & (t < 2.0), vu_amp(_dbm_vu(17)), vu_amp(_dbm_vu(-10)))
        x = a * np.sin(2 * np.pi * 1000 * t)
        y, _ = render(np.stack([x, x], 1), fs, ag=0, thr670=10, in670=11, tc670=tc, **F6)
        env = np.array([np.max(np.abs(y[k:k + 48, 0])) for k in range(0, n - 48, 48)])
        tt = np.arange(len(env)) * 48 / fs
        quiet = env[(tt > 0.5) & (tt < 0.95)].mean()
        after = (tt > 2.0)
        rec = tt[after][np.argmax(env[after] >= quiet * 10 ** (-1 / 20))] - 2.0
        ok &= check(f'TIME CONSTANT {tc}', spec * 0.5 <= rec <= spec * 1.5, f'{rec:.2f} s (manual {spec} s)')
    return ok


def aliasfc():
    print('alias (670): worst non-harmonic component re the tone, 3-15 dB of limiting')
    return _alias_of(F6, ((0, dict(thr670=10)), (6, dict(thr670=10)), (6, dict(thr670=6, in670=15))), '')


def clicksfc():
    print('clicks (670): settings switched during a 220 Hz tone; the largest second difference stays under 4x its steady value')
    return _clicks_of(F6, (('INPUT 11 -> 21', 'in670=21'), ('INPUT 11 -> 1', 'in670=1'), ('THRESHOLD 5 -> 10', 'thr670=10'),
                           ('THRESHOLD 5 -> 0', 'thr670=0'), ('TIME CONSTANT 3 -> 1', 'tc670=1'), ('TIME CONSTANT 3 -> 6', 'tc670=6'),
                           ('DC THRESHOLD -> 10', 'dc670=10'), ('slot A 670 -> LA2A', 'a=la2a'), ('quality STD -> HQ', 'quality=2'),
                           ('STEREO LINK -> DUAL', 'stereo=1'), ('SC HPF off -> 200 Hz', 'schpf=200'), ('AG off', 'ag=0')), {})


def autogainfc():
    print('auto gain (670): integrated loudness after it settles, against the bypassed signal (bar 0.2 dB)')
    grid = [dict(in670=i, thr670=t, tc670=c) for i in (11, 16, 21) for t in (3, 6, 10) for c in (1, 3, 6)]
    return _autogain_of(F6, grid)


def cpufc():
    print('cpu (670): one stereo instance, 48 kHz, block 256')
    return _cpu_of(['a=670', 'thr670=8'])


def latencynv():
    print('latency (33609): compressor and limiter out: the model is phase-linear')
    return _latency_of(N3, dict(comp=0, lim=0))


def nullnv():
    print('null (33609): MIX 0 % and BYPASS are bit-exact copies of the delayed input')
    return _null_of(N3)


def frnv():
    print('frequency response (33609): compressor and limiter out, -20 VU in; Neve: 20 Hz - 20 kHz +-0.5 dB')
    return _fr_of(N3, dict(comp=0, lim=0), (20, 20000), 0.5)


def staticnv():
    print('static (33609): Neve\'s tests. RATIO: threshold -20 dBu, 100 ms, 0 -> +10 dBu in gives 6.5, 5, 3.5, 2.5, 1.5 dB more out')
    print('  (+-1, +-1, +-1, +-0.5, +-0.5); LIMIT: +8 dBu threshold, +10 -> +20 dBu in moves the output 0.1 +-0.1 dB, +20 in gives +8 out')
    fs = 48000
    ok = True

    def out_at(dbu, **kw):
        y, _ = render(_tone(fs, 1000, _dbm_vu(dbu), 2.0), fs, ag=0, **kw, **N3)
        return _level_vu(y, fs, 1.2, 1.9) + 4.0
    for r, (spec, tol) in enumerate(((6.5, 1.0), (5.0, 1.0), (3.5, 1.0), (2.5, 0.5), (1.5, 0.5)), 1):
        d = out_at(10, comp=1, lim=0, cthr=1, ratio=r, crec=1, gain=0) - out_at(0, comp=1, lim=0, cthr=1, ratio=r, crec=1, gain=0)
        ok &= check(f'RATIO position {r}', abs(d - spec) <= tol, f'{d:.2f} dB more out (Neve {spec})')
    o10 = out_at(10, comp=0, lim=1, lthr=9, lrec=1)
    o20 = out_at(20, comp=0, lim=1, lthr=9, lrec=1)
    ok &= check('limit ratio', abs(o20 - o10) <= 0.2, f'{o20 - o10:.2f} dB')
    ok &= check('limit level', abs(o20 - 8.0) <= 0.5, f'{o20:+.2f} dBu at +20 in (THRESHOLD +8)')
    return ok


def thdnv():
    print('distortion (33609), Neve\'s maxima: 0.075 % compressor and limiter out at +9 dBu; 0.2 % compressing 6:1, threshold')
    print('  -18 dBu, make-up full; 0.45 % limiting, +22 dBu in (1 kHz)')
    fs = 48000
    ok = True
    for name, dbu, kw, bar in (('both out, +9 dBu', 9, dict(comp=0, lim=0), 0.075),
                               ('compressing 6:1', 0, dict(comp=1, lim=0, ratio=5, cthr=2, gain=10, crec=3), 0.2),
                               ('limiting, +22 dBu in', 22, dict(comp=0, lim=1, lthr=9, lrec=4), 0.45)):
        y, _ = render(_tone(fs, 1000, _dbm_vu(dbu), 3.0), fs, ag=0, **kw, **N3)
        th, _ = _thd_of(y, fs, 1000)
        ok &= check(name, th <= bar, f'THD {th:.3f} % (max {bar} %)')
    return ok


def aliasnv():
    print('alias (33609): worst non-harmonic component re the tone; compressing and limiting')
    return _alias_of(N3, ((0, dict(comp=1, lim=0, cthr=6, ratio=4)), (8, dict(comp=0, lim=1, lthr=9, lfast=1)),
                          (6, dict(comp=1, lim=1, cthr=8, ratio=5, gain=6, lthr=13)),
                          (-6, dict(comp=0, lim=1, lthr=-35, lfast=1))), '')   # -14 dBu, below the unit's lowest


def clicksnv():
    print('clicks (33609): settings switched during a 220 Hz tone; the largest second difference stays under 4x its steady value')
    return _clicks_of(N3, (('COMPRESS out', 'comp=0'), ('LIMIT in', 'lim=1'), ('GAIN 0 -> 20', 'gain=10'), ('RATIO 2 -> 6', 'ratio=5'),
                           ('THRESHOLD -2 -> -20', 'cthr=1'), ('RECOVERY A1 -> 100', 'crec=1'), ('slot A 33609 -> 670', 'a=670'),
                           ('quality STD -> HQ', 'quality=2'), ('STEREO LINK -> DUAL', 'stereo=1'), ('SC HPF off -> 200 Hz', 'schpf=200'),
                           ('AG off', 'ag=0')), {}) \
        & _clicks_of(N3, (('LIMIT THRESHOLD -4 -> -14 dBu (below the unit\'s +4)', 'lthr=-35'),), dict(lim=1, lthr=-15))
    # (a jump into 13 dB or more of limiting at once makes the limiter attack as on a transient, a step of gain at
    # each peak, in the unit's range too: +15 -> +4 dBu into 13 dB, 4.2x)


def autogainnv():
    print('auto gain (33609): integrated loudness after it settles, against the bypassed signal (bar 0.2 dB)')
    grid = [dict(comp=1, lim=l, cthr=t, ratio=r, gain=g) for l in (0, 1) for t in (4, 10) for r in (2, 5) for g in (0, 6)]
    grid += [dict(comp=0, lim=1, lthr=-35), dict(comp=1, lim=1, cthr=1, ratio=5, gain=6, lthr=-35)]   # v1.3.2's extension
    return _autogain_of(N3, grid)


def cpunv():
    print('cpu (33609): one stereo instance, 48 kHz, block 256')
    return _cpu_of(['a=33609', 'lim=1'])


# ---------------------------------------------------------------- CLEAN
CL = dict(a='clean')
CLQ = dict(cthrd=0)          # quiet: the threshold at 0 dBFS, nothing reaches it


def latencycl():
    print('latency (CLEAN): group delay 200 Hz - 2 kHz against the reported latency; phase at 16 kHz')
    return _latency_of(CL, CLQ)


def nullcl():
    print('null (CLEAN): MIX 0 and BYPASS give back the input exactly')
    return _null_of(CL)


def frcl():
    print('frequency response (CLEAN), nothing compressing: against 1 kHz')
    return _fr_of(CL, CLQ, (20, 20000), 0.05)


def staticcl():
    print('static curve (CLEAN): a 1 kHz sine held 1 s, output peak against the curve (threshold -20 dBFS)')
    fs = 48000
    t = np.arange(int(fs * 1.5)) / fs
    ok = True
    for ratio, knee in ((2, 0), (4, 6), (100, 0), (8, 12)):
        worst = 0.0
        slope = -1.0 if ratio >= 100 else 1.0 / ratio - 1.0
        for lv in (-40, -26, -22, -20, -18, -14, -8, -2):
            x = 10 ** (lv / 20) * np.sin(2 * np.pi * 1000 * t)
            y, _ = render(np.stack([x, x], 1), fs, ag=0, cthrd=-20, cratio=ratio, cknee=knee, catt=1, crel=50, **CL)
            got = 20 * np.log10(np.max(np.abs(y[fs // 2:, 0]))) - lv
            over = lv + 20.0
            if knee > 0 and abs(2 * over) < knee: want = slope * (over + knee / 2) ** 2 / (2 * knee)
            else: want = slope * over if over > 0 else 0.0
            worst = max(worst, abs(got - want))
        ok &= check(f'ratio {"inf" if ratio >= 100 else ratio}, knee {knee} dB', worst < 0.05, f'worst {worst:.3f} dB off the curve')
    return ok


def _thd_cl(fs, f0, lvl_dbfs, kw, secs=3.0):
    t = np.arange(int(fs * secs)) / fs
    x = 10 ** (lvl_dbfs / 20) * np.sin(2 * np.pi * f0 * t)
    y, out = render(np.stack([x, x], 1), fs, ag=0, **kw, **CL)
    gr = float(out.split('gr_last ')[1].split()[0])
    seg = y[int(fs * 1.5):int(fs * 2.5), 0]
    w = np.kaiser(len(seg), 20.0)
    S = np.abs(np.fft.rfft(seg * w)); f = np.fft.rfftfreq(len(seg), 1 / fs)
    def band(fc): return np.sqrt(np.sum(S[np.abs(f - fc) < 6] ** 2))
    h1 = band(f0)
    hs = [band(k * f0) for k in range(2, 11) if k * f0 < 20000]
    return 100 * np.sqrt(np.sum(np.square(hs))) / h1, 20 * np.log10(hs[0] / h1 + 1e-20), 20 * np.log10(hs[1] / h1 + 1e-20), gr


def thdcl():
    print('THD (CLEAN): steady tones about 10 dB over the threshold (all the distortion is the moving gain)')
    fs = 48000
    rows = [('1 kHz, RATIO 4, ATT 10 ms, REL 200 ms (default)', 1000, dict(cthrd=-30, cratio=4)),
            ('100 Hz, defaults', 100, dict(cthrd=-30, cratio=4)),
            ('100 Hz, ATT 1 ms, REL 50 ms', 100, dict(cthrd=-30, cratio=4, catt=1, crel=50)),
            ('50 Hz, ATT 1 ms, REL 50 ms', 50, dict(cthrd=-30, cratio=4, catt=1, crel=50)),
            ('50 Hz, limiter: ATT 0.1 ms, REL 10 ms, RATIO inf', 50, dict(cthrd=-30, cratio=100, catt=0.1, crel=10)),
            ('1 kHz, limiter: ATT 0.1 ms, REL 10 ms, RATIO inf', 1000, dict(cthrd=-30, cratio=100, catt=0.1, crel=10)),
            ('100 Hz, RMS, ATT 1 ms, REL 50 ms', 100, dict(cthrd=-30, cratio=4, catt=1, crel=50, cdet=1))]
    for name, f0, kw in rows:
        thd, h2, h3, gr = _thd_cl(fs, f0, -20, kw)
        print(f'  INFO  {name}: THD {thd:.4f}% (H2 {h2:.0f} dB, H3 {h3:.0f} dB), GR {gr:.1f} dB')
    thd, _, _, _ = _thd_cl(fs, 1000, -20, rows[0][2])
    return check('1 kHz at the default timing', thd < 0.001, f'{thd:.5f}% (bar 0.001%, -100 dB)')


def aliascl():
    print('alias (CLEAN): worst non-harmonic component re the tone; heavy, fast settings')
    return _alias_of(CL, ((0, dict(cthrd=-40, cratio=100, catt=0.1, crel=10)), (0, dict(cthrd=-30, cratio=4, catt=1, crel=50, cdet=1)),
                          (6, dict(cthrd=-36, cratio=8, catt=0.1, crel=10, cknee=0))), '')


def clickscl():
    print('clicks (CLEAN): settings switched during a 220 Hz tone; the largest second difference stays under 4x its steady value')
    base = dict(cthrd=-30, cratio=4)
    return _clicks_of(CL, (('INPUT 0 -> +12', 'cin=12'), ('THRESHOLD -30 -> -50', 'cthrd=-50'), ('RATIO 4 -> inf', 'cratio=100'),
                           ('ATTACK 10 -> 0.1 ms', 'catt=0.1'), ('RELEASE 200 -> 10 ms', 'crel=10'), ('KNEE 6 -> 0', 'cknee=0'),
                           ('PEAK -> RMS', 'cdet=1'), ('slot A CLEAN -> LA2A', 'a=la2a'),
                           ('quality STD -> HQ', 'quality=2'), ('STEREO LINK -> DUAL', 'stereo=1'), ('SC HPF off -> 200 Hz', 'schpf=200'),
                           ('AG off', 'ag=0')), base)


def autogaincl():
    print('auto gain (CLEAN): integrated loudness after it settles, against the bypassed signal (bar 0.2 dB)')
    grid = [dict(cthrd=t, cratio=r, catt=a, cin=i) for t in (-40, -24) for r in (2, 100) for a in (0.3, 30) for i in (-6, 6)]
    return _autogain_of(CL, grid)


def cpucl():
    print('cpu (CLEAN): one stereo instance, 48 kHz, block 256')
    return _cpu_of(['a=clean', 'cthrd=-30'])


def agbalance():
    """DUAL and M/S with AG on: auto gain keeps the overall level, not the balance. Turning one channel's (or the
    side's) level control up 10 dB moves it against the other by as much as it does with AG off (v1.3.1 made up
    each channel on its own, which undid the move). CLEAN with AG on makes up its own reduction, so its INPUT
    is then a level control: turned up 10 dB, that channel comes up 10 dB against the other."""
    print('auto gain on DUAL and M/S: one channel turned up 10 dB moves the balance as with AG off; CLEAN\'s INPUT 10 dB (bar 0.5 dB)')
    fs = 48000
    t = np.arange(fs * 8) / fs
    def tone(y, f):
        seg = y[fs * 5:fs * 8]; w = np.hanning(len(seg)); S = np.abs(np.fft.rfft(seg * w)); fr = np.fft.rfftfreq(len(seg), 1 / fs)
        return 20 * np.log10(S[np.abs(fr - f) < 5].max() * 2 / w.sum() + 1e-12)
    ok = True
    for stereo, name in ((2, 'M/S'), (1, 'DUAL')):
        a_, b_ = 0.1 * np.sin(2 * np.pi * 1000 * t), 0.05 * np.sin(2 * np.pi * 3000 * t)
        x = np.stack([a_ + b_, a_ - b_], 1) if stereo == 2 else np.stack([a_, 2 * b_], 1)
        def levels(y):
            if stereo == 2: return tone((y[:, 0] + y[:, 1]) / 2, 1000), tone((y[:, 0] - y[:, 1]) / 2, 3000)
            return tone(y[:, 0], 1000), tone(y[:, 1], 3000)
        for model, base, up in (('la2a', dict(gain=40, gain2=40, pr=30, pr2=30), dict(gain2=50)),
                                ('1176', dict(in76=-30, in762=-30, out76=-20, out762=-20), dict(out762=-10)),
                                ('clean', dict(cthrd=-30), dict(cin2=10))):
            moved = []
            for ag in (0, 1):
                l0 = levels(render(x, fs, a=model, stereo=stereo, ag=ag, **base)[0])
                l1 = levels(render(x, fs, a=model, stereo=stereo, ag=ag, **{**base, **up})[0])
                moved.append((l1[1] - l1[0]) - (l0[1] - l0[0]))
            want = 10.0 if model == 'clean' else moved[0]
            ok &= check(f'{name} {model}', abs(moved[1] - want) <= 0.5,
                        f'channel 2 against channel 1: AG off {moved[0]:+.1f} dB, AG on {moved[1]:+.1f} dB')
    return ok


CHECKS = {'agbalance': agbalance, 'latency': latency, 'null': null, 'alias': alias, 'thd': thd, 'clicks': clicks, 'autogain': autogain,
          'latency76': latency76, 'null76': null76, 'alias76': alias76, 'thd76': thd76, 'clicks76': clicks76,
          'autogain76': autogain76, 'cpu76': cpu76,
          'latency3a': latency3a, 'null3a': null3a, 'fr3a': fr3a, 'thd3a': thd3a, 'alias3a': alias3a,
          'clicks3a': clicks3a, 'autogain3a': autogain3a, 'cpu3a': cpu3a,
          'latencytg': latencytg, 'nulltg': nulltg, 'frtg': frtg, 'thdtg': thdtg, 'statictg': statictg, 'timetg': timetg,
          'aliastg': aliastg, 'clickstg': clickstg, 'autogaintg': autogaintg, 'cputg': cputg,
          'latencyfc': latencyfc, 'nullfc': nullfc, 'frfc': frfc, 'staticfc': staticfc, 'timefc': timefc, 'aliasfc': aliasfc,
          'clicksfc': clicksfc, 'autogainfc': autogainfc, 'cpufc': cpufc,
          'latencynv': latencynv, 'nullnv': nullnv, 'frnv': frnv, 'staticnv': staticnv, 'thdnv': thdnv, 'aliasnv': aliasnv,
          'clicksnv': clicksnv, 'autogainnv': autogainnv, 'cpunv': cpunv,
          'latencycl': latencycl, 'nullcl': nullcl, 'frcl': frcl, 'staticcl': staticcl, 'thdcl': thdcl, 'aliascl': aliascl,
          'clickscl': clickscl, 'autogaincl': autogaincl, 'cpucl': cpucl}

if __name__ == '__main__':
    names = [a for a in sys.argv[1:] if a in CHECKS]
    if 'all' in sys.argv[1:]: names = list(CHECKS)
    elif 'all76' in sys.argv[1:]: names = [k for k in CHECKS if k.endswith('76')]
    elif 'all3a' in sys.argv[1:]: names = [k for k in CHECKS if k.endswith('3a')]
    elif 'alltg' in sys.argv[1:]: names = [k for k in CHECKS if k.endswith('tg')]
    elif 'allfc' in sys.argv[1:]: names = [k for k in CHECKS if k.endswith('fc')]
    elif 'allnv' in sys.argv[1:]: names = [k for k in CHECKS if k.endswith('nv')]
    elif 'allcl' in sys.argv[1:]: names = [k for k in CHECKS if k.endswith('cl')]
    names = names or ['latency', 'null']
    allok = True
    for nm in names:
        allok &= CHECKS[nm]()
    print('ALL PASS' if allok else 'SOME CHECKS FAILED')
    sys.exit(0 if allok else 1)
