import rev_d, numpy as np, json, sys
from concurrent.futures import ProcessPoolExecutor
QCAL = 0.2844
def dbu_amp(L): return 0.7746 * 10 ** (L / 20) * np.sqrt(2)
def sim(ratio, att, rel, in_db, src, T, tmeas, out_pot=0.35, step="4u", trim=0.33):
    an = f'.tran {step} {T} {T - tmeas} {step}\n' + rev_d.wrdata(['v(outp)', 'v(n40)', 'v(p7)', 'v(n23)'])
    out, files = rev_d.run(rev_d.netlist(ratio=ratio, source=src, analysis=an, attack=(att - 1) / 6, release=(rel - 1) / 6,
                                         qbias=QCAL, out_pot=out_pot, in_level=10 ** (in_db / 20), trim=trim), timeout=3000)
    return rev_d.load(files['o.txt'])[1]
def thd(x, fs, f0, nh=9):
    x = x - np.mean(x); w = np.blackman(len(x)); S = np.abs(np.fft.rfft(x * w)); f = np.fft.rfftfreq(len(x), 1 / fs)
    a = [S[np.argmin(np.abs(f - k * f0))] for k in range(1, nh + 1)]
    return 100 * np.sqrt(sum(v * v for v in a[1:])) / a[0], [20 * np.log10(v / a[0] + 1e-20) for v in a[1:5]]
def resample(d, fs):
    t = d[:, 0]; tt = np.arange(t[0], t[-1], 1 / fs)
    return tt, [np.interp(tt, t, d[:, k]) for k in range(1, d.shape[1])]
def job(spec):
    kind, ratio, att, rel, in_db = spec
    L = 4.0
    if kind in ('thd1k', 'thd50'):
        f0 = 1000.0 if kind == 'thd1k' else 50.0
        T = 4.0
        d = sim(ratio, att, rel, in_db, f'Vs src 0 DC 0 SIN(0 {dbu_amp(L)} {f0})', T, 1.0)
        fs = 96000.0; t, (o, p, c, g) = resample(d, fs)
        gr_v = None
        th, h = thd(o, fs, f0)
        thp, hp = thd(p, fs, f0)
        return dict(spec=spec, thd_out=th, h_out=h, thd_pre=thp, h_pre=hp, pre_dbu=20 * np.log10(np.std(p) / 0.7746),
                    c22=float(np.mean(c)), gate=float(np.mean(g)))
    if kind == 'imd':
        a60 = dbu_amp(L) * 0.8; a7k = a60 / 4
        T = 4.0
        d = sim(ratio, att, rel, in_db, f'Vs src 0 DC 0 SIN(0 {a60} 60)\nVs2 src src2 DC 0 SIN(0 {a7k} 7000)'.replace('Vs src 0', 'Vs src2 0').replace('Vs2 src src2', 'Vs2 src src2'), T, 1.0)
        fs = 96000.0; t, (o, p, c, g) = resample(d, fs)
        x = o - np.mean(o)
        # SMPTE: demodulate the 7 kHz carrier's amplitude modulation
        from scipy.signal import butter, sosfiltfilt, hilbert
        bp = sosfiltfilt(butter(4, [5000, 9000], 'bandpass', fs=fs, output='sos'), x)
        env = np.abs(hilbert(bp))[int(0.1 * fs):-int(0.1 * fs)]
        lp = sosfiltfilt(butter(4, 2000, 'lowpass', fs=fs, output='sos'), env - np.mean(env))
        return dict(spec=spec, imd=100 * np.sqrt(np.mean(lp ** 2)) / np.mean(env), c22=float(np.mean(c)))
if __name__ == '__main__':
    specs = [('thd1k', 20, 7, 7, -4.0), ('thd50', 20, 7, 7, -4.0),
             ('imd', 4, 1, 7, -9.5), ('imd', 'all', 7, 7, -10.0), ('imd', 4, 3, 5, -9.5), ('imd', 4, 3, 7, -9.5),
             ('imd', 4, 7, 7, -9.5), ('imd', 20, 7, 7, -4.0)]
    with ProcessPoolExecutor(2) as ex:
        res = list(ex.map(job, specs))
    json.dump(res, open('/tmp/dist.json', 'w'), default=float)
    for r in res: print(r)
