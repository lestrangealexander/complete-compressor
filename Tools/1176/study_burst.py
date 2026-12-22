import rev_d, numpy as np, json
from study_dist import dbu_amp, QCAL
# 1 kHz: 0 dBu for 1 s, +12 dBu for 2 s, 0 dBu for 4 s (A3 R7 4:1, input set so 0 dBu sits at the threshold)
a0, a1 = dbu_amp(0), dbu_amp(12)
src = (f'Vs src 0 DC 0 AM({a1 - a0} {a0} ... )')
# PWL envelope times sine (B source)
src = (f'Benv env 0 V=pwl(time, 0, {a0}, 1, {a0}, 1.0001, {a1}, 3, {a1}, 3.0001, {a0}, 8, {a0})\n'
       f'Bs src 0 V=v(env)*sin(2*3.14159265358979*1000*time)')
an = '.tran 5u 7 0 5u\n' + rev_d.wrdata(['v(outp)', 'v(n40)', 'v(p7)', 'v(n23)', 'v(n26)'])
out, files = rev_d.run(rev_d.netlist(ratio=4, source=src, analysis=an, attack=2 / 6, release=1.0, qbias=QCAL, out_pot=0.35,
                                     in_level=10 ** (-12 / 20), trim=0.33), timeout=3000)
names, d = rev_d.load(files['o.txt'])
t = d[:, 0]; pre = d[:, 2] - 10.41
# envelope: rms over 2 ms windows
edges = np.arange(0, 7, 0.002)
env = np.array([np.sqrt(np.mean(pre[(t >= a) & (t < a + 0.002)] ** 2)) for a in edges])
gin = np.where((edges >= 1) & (edges < 3), 12.0, 0.0)
lvl = 20 * np.log10(env + 1e-9)
gr = (lvl[400] if False else 0)
base = np.mean(lvl[(edges > 0.6) & (edges < 0.98)])
gr = gin - (lvl - base)   # extra gain reduction relative to the baseline
np.save('/tmp/burst.npy', np.stack([edges, gr]))
for tt in (1.002, 1.004, 1.006, 1.01, 1.02, 1.05, 1.1, 1.2, 1.5, 2.0, 2.5, 2.99, 3.004, 3.01, 3.02, 3.05, 3.1, 3.2, 3.5, 4.0, 5.0, 6.0, 6.9):
    k = np.argmin(np.abs(edges - tt))
    c = d[np.argmin(np.abs(t - tt)), 3]; g = d[np.argmin(np.abs(t - tt)), 4]; n26 = d[np.argmin(np.abs(t - tt)), 5]
    print(f't {tt:6.3f}  extra GR {gr[k]:6.2f} dB   C22 {c:+.3f}  gate {g:+.3f}  N26 {n26:+.3f}')
