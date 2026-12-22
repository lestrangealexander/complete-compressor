import numpy as np, probe, sys
from scipy.signal import butter, sosfiltfilt, hilbert
fs = probe.FS
tune = [float(v) for v in sys.argv[1:]] if len(sys.argv) > 4 else None
def imd(ratio, att, rel, in_db):
    t = np.arange(int(4 * fs)) / fs
    a60 = probe.dbu_amp(4) * 0.8
    x = a60 * np.sin(2 * np.pi * 60 * t) + a60 / 4 * np.sin(2 * np.pi * 7000 * t)
    y, gr = probe.run(x, in_db, -30.1, att, rel, probe.RATIO[ratio], tune)
    seg = y[-int(1.0 * fs):]; seg = seg - np.mean(seg)
    bp = sosfiltfilt(butter(4, [5000, 9000], 'bandpass', fs=fs, output='sos'), seg)
    env = np.abs(hilbert(bp))[int(0.1 * fs):-int(0.1 * fs)]
    lp = sosfiltfilt(butter(4, 2000, 'lowpass', fs=fs, output='sos'), env - np.mean(env))
    return 100 * np.sqrt(np.mean(lp ** 2)) / np.mean(env), float(np.mean(gr[-100:, 0]))
def thdrun(f0):
    t = np.arange(int(4 * fs)) / fs
    y, gr = probe.run(probe.dbu_amp(4) * np.sin(2 * np.pi * f0 * t), -4.0, -30.1, 7, 7, 3, tune)
    return probe.thd(y[-int(1.0 * fs):], fs, f0), float(np.mean(gr[-100:, 0]))
for f0, ref in ((1000.0, '0.088 % [-65 -66]'), (50.0, '1.39 % [-42.8 -40.2]')):
    (t_, h), g = thdrun(f0)
    print(f'THD {f0:.0f} Hz 20:1 A7R7: plugin {t_:.3f} % {h}  (meter GR {g:.1f} dB)   spice-null {ref}')
for spec, ref, meas in (((4, 1, 7, -5.5), 0.58, 2.52), (('all', 7, 7, -5.0), 22.3, 18.53), ((4, 3, 5, -5.5), 0.14, 0.52),
                        ((4, 3, 7, -5.5), 0.60, 2.20), ((4, 7, 7, -5.5), 0.63, 2.10), ((20, 7, 7, -3.3), 1.14, 2.88)):
    v, g = imd(*spec)
    print(f'IMD {str(spec):22s}: plugin {v:6.2f} %  spice-null {ref:6.2f} %  measured {meas:6.2f} %   (meter GR {g:.1f} dB)')
