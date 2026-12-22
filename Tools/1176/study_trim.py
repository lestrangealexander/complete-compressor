import rev_d, numpy as np, json
from concurrent.futures import ProcessPoolExecutor
from study_dist import dbu_amp, thd, resample, QCAL
def job(trim):
    an = '.tran 4u 2.5 1.5 4u\n' + rev_d.wrdata(['v(outp)', 'v(n40)'])
    out, files = rev_d.run(rev_d.netlist(ratio=20, source=f'Vs src 0 DC 0 SIN(0 {dbu_amp(4)} 1000)', analysis=an, attack=1, release=1,
                                         qbias=QCAL, out_pot=0.35, in_level=10 ** (-4 / 20), trim=trim), timeout=3000)
    d = rev_d.load(files['o.txt'])[1]
    t, (o, p) = resample(d, 96000.0)
    return trim, thd(p, 96000.0, 1000.0), thd(o, 96000.0, 1000.0)
if __name__ == '__main__':
    with ProcessPoolExecutor(2) as ex:
        for trim, (tp, hp), (to, ho) in ex.map(job, [0.0, 0.1, 0.2, 0.3, 0.4]):
            print(f'R86 {100 * trim:5.1f} ohm: preamp THD {tp:.3f} % H2..H5 {np.round(hp, 1)} | out THD {to:.3f} %')
