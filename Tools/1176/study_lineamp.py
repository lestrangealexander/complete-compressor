import rev_d, numpy as np
from concurrent.futures import ProcessPoolExecutor
from study_dist import dbu_amp, thd, resample
def job(spec):
    target_out, f0 = spec
    # FET off; input knob sets the level; output pot at max: 45 dB through the unit
    L = target_out - 45.0
    an = f'.tran 2u {0.3 if f0 > 100 else 1.0} {0.2 if f0 > 100 else 0.6} 2u\n' + rev_d.wrdata(['v(outp)', 'v(n40)', 'v(brown)', 'v(q6e)'])
    out, files = rev_d.run(rev_d.netlist(ratio=4, source=f'Vs src 0 DC 0 SIN(0 {dbu_amp(L)} {f0})', analysis=an, qbias=0.95, out_pot=1.0), timeout=3000)
    d = rev_d.load(files['o.txt'])[1]
    t, (o, p, b, e) = resample(d, 192000.0)
    to, ho = thd(o, 192000.0, f0); tp, hp = thd(p, 192000.0, f0)
    return target_out, f0, 20 * np.log10(np.std(o) / 0.7746), to, ho, tp, float(b.min()), float(b.max()), float(e.min()), float(e.max())
if __name__ == '__main__':
    specs = [(L, 1000.0) for L in (0, 9, 16, 20, 22, 24, 26, 28)] + [(L, 40.0) for L in (4, 16, 22)]
    with ProcessPoolExecutor(2) as ex:
        for r in ex.map(job, specs):
            print(f'target {r[0]:+3d} @ {r[1]:6.0f} Hz: out {r[2]:+6.2f} dBu THD {r[3]:7.3f} % H2..H5 {np.round(r[4], 1)}  preamp THD {r[5]:.3f} %  Vc {r[6]:.1f}..{r[7]:.1f} Ve {r[8]:.2f}..{r[9]:.2f}')
