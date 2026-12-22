import numpy as np, json, probe
sp = json.load(open('/tmp/static.json'))
out_db = -30.1
for ratio in (4, 8, 12, 20, 'all'):
    rows = [r for r in sp if r and r['ratio'] == ratio]
    base_spice = rows[0]['pre'] - rows[0]['L']
    line = []
    ref = None
    for r in rows:
        L = r['L']
        t = np.arange(int(4.0 * probe.FS)) / probe.FS
        x = probe.dbu_amp(L) * np.sin(2 * np.pi * 1000 * t)
        y, gr = probe.run(x, 0.0, out_db, 4, 4, probe.RATIO[ratio])
        seg = y[-int(0.2 * probe.FS):]
        lvl = 20 * np.log10(np.std(seg) / 0.7746)
        if ref is None: ref = lvl - L
        gr_p = (L + ref) - lvl
        gr_s = (L + base_spice) - r['pre']
        line.append(f"{L:+d}: {gr_s:5.2f}/{gr_p:5.2f}")
    print(f"{str(ratio):>4}  GR spice/plugin (dB) by input level: " + '  '.join(line))
