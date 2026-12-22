import rev_d, numpy as np
from concurrent.futures import ProcessPoolExecutor
from study_dist import dbu_amp, thd, resample, QCAL
def job(spec):
    L_in, in_db, out_pot = spec
    an = '.tran 2u 0.4 0.3 2u\n' + rev_d.wrdata(['v(outp)', 'v(n40)', 'v(n21)'])
    txt = rev_d.netlist(ratio=4, source=f'Vs src 0 DC 0 SIN(0 {dbu_amp(L_in)} 1000)', analysis=an, qbias=QCAL, out_pot=out_pot,
                        in_level=10 ** (in_db / 20), trim=0.33).replace('R54 p19 pa 470', 'R54 p19 pa 1e12')
    out, files = rev_d.run(txt, timeout=3000)
    d = rev_d.load(files['o.txt'])[1]
    t, (o, p, v) = resample(d, 192000.0)
    to, ho = thd(o, 192000.0, 1000.0); tp, hp = thd(p, 192000.0, 1000.0)
    return spec, 20 * np.log10(np.std(o) / 0.7746), 20 * np.log10(np.std(p) / 0.7746), 20 * np.log10(np.std(v) / 0.7746), to, ho, tp, hp
if __name__ == '__main__':
    specs = [(L, 0.0, 0.6) for L in (-20, -10, -4, 0, 4)] + [(L, -20.0, 1.0) for L in (0, 8, 14)]
    with ProcessPoolExecutor(2) as ex:
        for s, o, p, v, to, ho, tp, hp in ex.map(job, specs):
            print(f'in {s[0]:+4.0f} dBu knob {s[1]:+5.1f} dB outpot {s[2]}: FET node {v:+6.1f} dBu pre {p:+6.1f} out {o:+6.1f} | out THD {to:.3f} % H2..H5 {np.round(ho, 1)} | pre THD {tp:.3f} % {np.round(hp, 1)}')
