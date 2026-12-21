#!/usr/bin/env python3
"""Fit the LA2A model's constants to recordings of a real LA-2A (the SignalTrain LA2A dataset, CC BY 4.0:
https://zenodo.org/records/3824876 , Hawley, Colburn and Mimilakis, AES 2019).

The dataset runs the same programme through a Teletronix LA-2A at Peak Reduction 0..100 in steps of 5, in
both positions of the Comp/Limit switch, at a fixed output gain. This script cuts excerpts from as many
settings as are on disk, runs the plug-in's own LA2A model on them (Tools/fit/la2a_api.cpp, through
ctypes) and adjusts the model's constants until its level over time matches the hardware's.

Build the library first:
  g++ -std=c++20 -O3 -shared -fPIC -o build_cli/libla2a.so Tools/fit/la2a_api.cpp Source/models/La2a.cpp Source/models/TubeAmp.cpp

  python3 Tools/fit/fit_la2a.py --data <dataset dir> [--iters 400] [--out Tools/fit/la2a_fit.json]
"""
import argparse, ctypes, glob, json, os, re, sys, time
import numpy as np
import soundfile as sf
from scipy.optimize import minimize, least_squares
from scipy.signal import resample_poly

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LIB = ctypes.CDLL(os.path.join(ROOT, 'build_cli', 'libla2a.so'))
NT = LIB.la2a_tuning_count()
FP = ctypes.POINTER(ctypes.c_float)
DP = ctypes.POINTER(ctypes.c_double)
LIB.la2a_process.argtypes = [FP, FP, FP, ctypes.c_int, ctypes.c_double, ctypes.c_int, DP,
                             ctypes.c_double, ctypes.c_double, ctypes.c_int, ctypes.c_int, ctypes.c_double, ctypes.c_double]
NAMES = ['inHpHz', 'inSat', 'inHystV', 'inHystW', 'outHpHz', 'outSat', 'outHystV', 'outHystW', 'outLpHz', 'outLpQ', 'rSeries', 'rLimit', 'rParallel', 'rDark',
         'ampMaxGain', 'ampH2', 'ampClipV', 'ampKnee', 'scGainDb', 'hfEmphasisDb', 'hfEmphasisHz', 'drvClipV', 'drvKnee',
         'elTau', 'kCell', 'q', 'tauAttack', 'tauFast', 'memShare', 'tauCharge', 'tauSlow', 'history', 'gainTaper', 'prTaper']
assert len(NAMES) == NT


def default_tuning(voice=1):
    t = np.zeros(NT)
    LIB.la2a_default_tuning(voice, t.ctypes.data_as(DP))
    return t


def run(x, fs, tuning, pr, mode, in_gain_db, factor_index=0, gain=40.0):
    x = np.ascontiguousarray(x, dtype=np.float32)
    y = np.zeros_like(x)
    gr = np.zeros_like(x)
    tt = np.ascontiguousarray(tuning, dtype=np.float64)
    LIB.la2a_process(x.ctypes.data_as(FP), y.ctypes.data_as(FP), gr.ctypes.data_as(FP), len(x), fs, factor_index,
                     tt.ctypes.data_as(DP), pr, gain, mode, 1, 50.0, 10 ** (in_gain_db / 20))
    return y, gr


def env_db(x, frame=441, hop=220):
    n = (len(x) - frame) // hop
    idx = np.arange(frame)[None, :] + hop * np.arange(n)[:, None]
    return 10 * np.log10(np.mean(x[idx].astype(np.float64) ** 2, axis=1) + 1e-12)


def find_pairs(data):
    pairs = []
    for t in glob.glob(os.path.join(data, '*', 'target_*_LA2A_*__*__*.wav')):
        m = re.search(r'target_(\d+)_LA2A_(\w+?)__(\d)__(\d+)\.wav$', t)
        if not m:
            continue
        i = os.path.join(os.path.dirname(t), f'input_{m.group(1)}_.wav')
        if os.path.exists(i):
            try:
                if sf.info(t).frames > 0 and sf.info(i).frames == sf.info(t).frames:
                    pairs.append(dict(input=i, target=t, id=int(m.group(1)), cfg=m.group(2), switch=int(m.group(3)), pr=int(m.group(4))))
            except Exception:
                pass
    return sorted(pairs, key=lambda p: (p['switch'], p['pr'], p['id']))


def load_excerpts(pairs, per_pair=3, pre=10.0, length=10.0, max_pairs=200, decimate=2):
    """Cuts `per_pair` excerpts from each pair (pre-roll to settle the cell's memory, then the scored part)."""
    seen = {}
    chosen = []
    for p in pairs:
        key = (p['cfg'], p['switch'], p['pr'])
        if key in seen:
            continue
        seen[key] = 1
        chosen.append(p)
    chosen = chosen[:max_pairs]
    ex = []
    for p in chosen:
        info = sf.info(p['input'])
        fs = info.samplerate
        n = info.frames
        tot = int((pre + length) * fs)
        # Parts of the SignalTrain recordings don't match their input file (the output stops correlating with
        # the input even with no gain reduction), so only excerpts whose output follows the input closely
        # (median correlation over quarter-second windows, which slow gain changes hardly affect) are used.
        cands = []
        for start in range(int(fs * 5), n - tot - int(fs * 5), int(fs * 20)):
            x, _ = sf.read(p['input'], start=start + int(pre * fs), frames=int(length * fs), dtype='float32')
            y, _ = sf.read(p['target'], start=start + int(pre * fs), frames=int(length * fs), dtype='float32')
            w = fs // 4
            k = len(x) // w
            a = x[:k * w].reshape(k, w).astype(np.float64)
            b = y[:k * w].reshape(k, w).astype(np.float64)
            ea, eb = np.sum(a * a, 1), np.sum(b * b, 1)
            ok = ea > 1e-6 * w
            if ok.sum() < k * 0.7:
                continue
            corr = np.abs(np.sum(a * b, 1))[ok] / np.sqrt(ea[ok] * eb[ok] + 1e-20)
            lvl = 10 * np.log10(np.mean(ea[ok]) / w)
            cands.append((float(np.median(corr)), start, lvl))
        good = [c for c in cands if c[0] > 0.985]
        # spread over loudness: sort by level and take evenly spaced ones
        good.sort(key=lambda c: c[2])
        take = [good[int(round(j * (len(good) - 1) / max(1, per_pair - 1)))] for j in range(per_pair)] if good else []
        seen_starts = set()
        for corr, start, lvl in take:
            if start in seen_starts:
                continue
            seen_starts.add(start)
            x, _ = sf.read(p['input'], start=start, frames=tot, dtype='float32')
            y, _ = sf.read(p['target'], start=start, frames=tot, dtype='float32')
            if decimate > 1:
                x = resample_poly(x, 1, decimate).astype(np.float32)
                y = resample_poly(y, 1, decimate).astype(np.float32)
            f2 = fs // decimate
            ex.append(dict(x=x, y=y, fs=f2, pr=p['pr'], switch=p['switch'], cfg=p['cfg'], pre=int(pre * f2), corr=corr, lvl=lvl,
                           ydb=env_db(y[int(pre * f2):], frame=f2 // 50, hop=f2 // 100)))
        print(f"  {p['cfg']}:{'L' if p['switch'] else 'C'}{p['pr']}: {len(good)} of {len(cands)} windows usable; "
              + ', '.join(f'{e["lvl"]:.0f} dB' for e in ex if e['pr'] == p['pr'] and e['switch'] == p['switch'] and e['cfg'] == p['cfg']), flush=True)
    return chosen, ex


# what the fit adjusts: (name, lower, upper, log-scaled)
FREE = [('scGainDb', 10, 120, False), ('kCell', 1e-9, 1e-1, True), ('q', 0.2, 3.0, False), ('elTau', 5e-5, 0.03, True),
        ('tauAttack', 2e-4, 0.08, True), ('tauFast', 0.005, 0.6, True), ('memShare', 0.02, 5.0, True),
        ('tauCharge', 0.02, 20.0, True), ('tauSlow', 0.05, 30.0, True), ('history', 0.0, 10.0, False),
        ('drvClipV', 5, 5000, True), ('prTaper', 1.5, 2000, True)]


def to_vec(t, in_gain):
    v = []
    for name, lo, hi, lg in FREE:
        val = t[NAMES.index(name)]
        v.append(np.log(val) if lg else val)
    v.append(in_gain)
    return np.array(v)


def from_vec(v, base):
    t = base.copy()
    for (name, lo, hi, lg), val in zip(FREE, v[:-1]):
        val = np.exp(val) if lg else val
        t[NAMES.index(name)] = float(np.clip(val, lo, hi))
    return t, float(v[-1])


def residuals(t, in_gain, ex, mode_of_switch, detail=False):
    """Per-frame level error (dB), after one output offset per recording session (2c, 3c: the unit's
    GAIN and the converters' levels are unknown and may differ between sessions)."""
    outs = []
    for e in ex:
        y, gr = run(e['x'], e['fs'], t, e['pr'], mode_of_switch[e['switch']], in_gain)
        outs.append((e, env_db(y[e['pre']:], frame=e['fs'] // 50, hop=e['fs'] // 100), gr))
    offs = {}
    for cfg in sorted({e['cfg'] for e in ex}):
        d = np.concatenate([o[0]['ydb'][o[0]['ydb'] > -55] - o[1][o[0]['ydb'] > -55] for o in outs if o[0]['cfg'] == cfg])
        offs[cfg] = float(np.mean(d)) if len(d) else 0.0
    res, per = [], []
    for e, mdb, gr in outs:
        m = e['ydb'] > -55
        r = (e['ydb'] - mdb - offs[e['cfg']])[m]
        res.append(r)
        if detail:
                per.append((e['cfg'], e['switch'], e['pr'], float(np.sqrt(np.mean(r ** 2))), float(np.mean(gr[e['pre']:])), float(np.mean(r))))
    r = np.concatenate(res)
    return (r, offs, per) if detail else r


def evaluate(t, in_gain, ex, mode_of_switch, detail=False):
    if detail:
        r, offs, per = residuals(t, in_gain, ex, mode_of_switch, True)
        return float(np.mean(r ** 2)), offs, per
    return float(np.mean(residuals(t, in_gain, ex, mode_of_switch) ** 2))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--data', required=True)
    ap.add_argument('--iters', type=int, default=400)
    ap.add_argument('--out', default=os.path.join(HERE, 'la2a_fit.json'))
    ap.add_argument('--per-pair', type=int, default=3)
    ap.add_argument('--swap-modes', action='store_true', help='switch 0 = LIMIT (default: 0 = COMPRESS)')
    ap.add_argument('--start', default=None, help='JSON from an earlier fit to start from')
    ap.add_argument('--bound', action='append', default=[], help='name=lo:hi, to narrow a constant (e.g. tauSlow=0.8:30)')
    ap.add_argument('--set', action='append', default=[], help='name=value, a starting value')
    args = ap.parse_args()

    pairs = find_pairs(args.data)
    chosen, ex = load_excerpts(pairs, per_pair=args.per_pair)
    print(f'{len(pairs)} complete pairs on disk; fitting on {len(chosen)} settings, {len(ex)} excerpts:')
    print('  ' + ', '.join(f"{p['cfg']}:{'L' if p['switch'] else 'C'}{p['pr']}" for p in chosen))
    mode_of_switch = {0: 1, 1: 0} if args.swap_modes else {0: 0, 1: 1}
    for b in args.bound:
        name, rng = b.split('=')
        lo_, hi_ = (float(v) for v in rng.split(':'))
        for i, f in enumerate(FREE):
            if f[0] == name:
                FREE[i] = (name, lo_, hi_, f[3])

    base = default_tuning(1)
    in_gain = 18.0
    if args.start and os.path.exists(args.start):
        st = json.load(open(args.start))
        for k, v in st['tuning'].items():
            base[NAMES.index(k)] = v
        in_gain = st['in_gain_db']
    for sv in args.set:
        name, val = sv.split('=')
        base[NAMES.index(name)] = float(val)
    for name, lo_, hi_, lg in FREE:
        base[NAMES.index(name)] = float(np.clip(base[NAMES.index(name)], lo_ * 1.0001, hi_ * 0.9999))
    v0 = to_vec(base, in_gain)
    t0 = time.time()
    c0 = evaluate(base, in_gain, ex, mode_of_switch)
    print(f'start: rms error {np.sqrt(c0):.3f} dB ({time.time() - t0:.1f} s per evaluation)')
    best = [c0, v0]
    calls = [0]

    def f(v):
        t, g = from_vec(v, base)
        c = evaluate(t, g, ex, mode_of_switch)
        calls[0] += 1
        if c < best[0]:
            best[0], best[1] = c, v.copy()
        if calls[0] % 25 == 0:
            print(f'  {calls[0]} evals, best rms {np.sqrt(best[0]):.3f} dB', flush=True)
        return c

    lo = np.array([np.log(l) if lg else l for _, l, h, lg in FREE] + [-30.0])
    hi = np.array([np.log(h) if lg else h for _, l, h, lg in FREE] + [40.0])
    v0 = np.clip(v0, lo + 1e-6, hi - 1e-6)

    def fr(v):
        t, g = from_vec(v, base)
        r = residuals(t, g, ex, mode_of_switch)
        calls[0] += 1
        c = float(np.mean(r ** 2))
        if c < best[0]:
            best[0], best[1] = c, v.copy()
        if calls[0] % 25 == 0:
            print(f'  {calls[0]} evals, best rms {np.sqrt(best[0]):.3f} dB', flush=True)
            tb, gb = from_vec(best[1], base)
            json.dump(dict(tuning={n: float(tb[i]) for i, n in enumerate(NAMES)}, in_gain_db=gb, rms_db=float(np.sqrt(best[0])),
                           partial=True), open(args.out, 'w'), indent=1)
        return r / np.sqrt(len(r))

    least_squares(fr, v0, bounds=(lo, hi), diff_step=0.02, x_scale='jac', max_nfev=args.iters, method='trf')
    t, g = from_vec(best[1], base)
    cost, offs, per = evaluate(t, g, ex, mode_of_switch, detail=True)
    print(f'done: rms error {np.sqrt(cost):.3f} dB; output offsets {offs}; input gain {g:.2f} dB')
    for cfg, s, pr, e, mgr, bias in per:
        print(f"  {cfg} {'LIMIT' if mode_of_switch[s] else 'COMP '} PR {pr:3d}: {e:.2f} dB rms (bias {bias:+.2f}), mean GR {mgr:.1f} dB")
    res = dict(tuning={n: float(t[i]) for i, n in enumerate(NAMES)}, in_gain_db=g, offsets=offs, rms_db=float(np.sqrt(cost)),
               settings=[f"{p['cfg']}:{'L' if p['switch'] else 'C'}{p['pr']}" for p in chosen], swap_modes=args.swap_modes)
    json.dump(res, open(args.out, 'w'), indent=1)
    print('wrote', args.out)


if __name__ == '__main__':
    main()
