import rev_d, numpy as np, sys, time, json
from concurrent.futures import ProcessPoolExecutor
QCAL = 0.2844
def level(ratio, L, f=1000.0, T=4.0, attack=0.5, release=1.0, qbias=QCAL, out_pot=1.0):
    a = 0.7746 * 10 ** (L / 20) * np.sqrt(2)
    src = f'Vs src 0 DC 0 SIN(0 {a} {f})'
    an = (f'.tran 5u {T} {T - 0.2} 5u\n' + rev_d.wrdata(['v(outp)', 'v(n40)', 'v(p7)', 'v(n23)', 'v(n21)']))
    out, files = rev_d.run(rev_d.netlist(ratio=ratio, source=src, analysis=an, attack=attack, release=release,
                                         qbias=qbias, out_pot=out_pot))
    if 'o.txt' not in files: return None
    names, d = rev_d.load(files['o.txt'])
    rms = lambda x: np.sqrt(np.mean((x - np.mean(x)) ** 2))
    o = 20 * np.log10(rms(d[:, 1]) / 0.7746)
    p = 20 * np.log10(rms(d[:, 2]) / 0.7746)
    return dict(ratio=ratio, L=L, out=o, pre=p, c22=float(np.mean(d[:, 3])), gate=float(np.mean(d[:, 4])))
def job(args):
    ratio, L = args
    return level(ratio, L, release=0.5, out_pot=0.5)
if __name__ == '__main__':
    jobs = [(r, L) for r in (4, 8, 12, 20, 'all') for L in range(-40, 15, 5)]
    with ProcessPoolExecutor(2) as ex:
        res = list(ex.map(job, jobs))
    json.dump(res, open('/tmp/static.json', 'w'), default=float)
    for r in res:
        if r: print(f"{str(r['ratio']):>4} in {r['L']:+4d} dBu  pre {r['pre']:+6.2f}  GR {r['L'] + 20.93 - r['pre']:5.2f} dB  c22 {r['c22']:+.3f}  gate {r['gate']:+.3f}")
