import numpy as np, probe, sys
# optional: kappa gateShare beta vto smooth (the circuit simulation's FET: 0 0.75 1.125e-3 -1.372 0.001)
tune = [float(v) for v in sys.argv[1:]] if len(sys.argv) > 4 else None
fs = probe.FS
t = np.arange(int(7 * fs)) / fs
env = np.where((t >= 1) & (t < 3), probe.dbu_amp(12), probe.dbu_amp(0))
x = env * np.sin(2 * np.pi * 1000 * t)
y, gr = probe.run(x, -12.0, -30.1, 3, 7, 0, tune)
edges = np.arange(0, 7 - 0.002, 0.002)
lv = np.array([20 * np.log10(np.std(y[int(a * fs):int((a + 0.002) * fs)]) + 1e-12) for a in edges])
base = np.mean(lv[(edges > 0.6) & (edges < 0.98)])
gin = np.where((edges >= 1) & (edges < 3), 12.0, 0.0)
extra = gin - (lv - base)
spice = {1.002: 7.15, 1.004: 7.64, 1.006: 7.86, 1.01: 8.06, 1.02: 8.19, 1.05: 8.24, 1.1: 8.29, 1.2: 8.38, 1.5: 8.60, 2.0: 8.79, 2.5: 8.88, 2.99: 8.92,
         3.004: 8.67, 3.01: 8.40, 3.02: 8.00, 3.05: 7.04, 3.1: 6.06, 3.2: 5.16, 3.5: 3.99, 4.0: 2.59, 5.0: 0.96, 6.0: 0.33, 6.9: 0.15}
for tt, s in spice.items():
    k = np.argmin(np.abs(edges - tt))
    print(f't {tt:6.3f}  extra GR spice {s:5.2f}  plugin {extra[k]:5.2f}')
