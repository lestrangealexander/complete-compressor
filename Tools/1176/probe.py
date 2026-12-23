"""Runs the plug-in's 1176 model (build_cli/m1176_probe) on the same tests as the circuit simulation."""
import numpy as np, subprocess, tempfile, os
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BIN = os.environ.get('PROBE_BIN', os.path.join(ROOT, 'build_cli', 'm1176_probe'))
FS = 192000.0
def run(x, in_db, out_db, attack, release, ratio, tune=None, fs=FS):
    with tempfile.TemporaryDirectory() as d:
        a, b = os.path.join(d, 'i.f32'), os.path.join(d, 'o.f32')
        np.asarray(x, np.float32).tofile(a)
        args = [BIN, str(fs), str(in_db), str(out_db), str(attack), str(release), str(ratio), a, b]
        if tune: args += [str(v) for v in tune]
        subprocess.run(args, check=True)
        y = np.fromfile(b, np.float32)
        gr = np.fromfile(b + '.gr', np.float32).reshape(-1, 2)
    return y, gr
def dbu_amp(L): return 0.7746 * 10 ** (L / 20) * np.sqrt(2)
def thd(x, fs, f0, nh=9):
    x = x - np.mean(x); w = np.blackman(len(x)); S = np.abs(np.fft.rfft(x * w)); f = np.fft.rfftfreq(len(x), 1 / fs)
    a = [S[np.argmin(np.abs(f - k * f0))] for k in range(1, nh + 1)]
    return 100 * np.sqrt(sum(v * v for v in a[1:])) / a[0], [round(20 * np.log10(v / a[0] + 1e-20), 1) for v in a[1:5]]
RATIO = {4: 0, 8: 1, 12: 2, 20: 3, 'all': 4}
