#!/usr/bin/env python3
"""Fits the LA3A's sidechain (gain to the panel, the lamp driver's swing and knee) to UREI's static curves.

Targets: the hand-drawn 'LA-3A typical GR curves' in the UREI manual (3/2/71; 50 dB position, COMPRESS and
LIMIT), read as gain reduction against input level (dBm = dBu here). PEAK REDUCTION fully up (the
manual's -30 dBm threshold of limiting at the 50 dB position). Runs diag/la3a_static (a 1 kHz tone held for
4 s, the output over its last 0.5 s), built from Tools/la3a/la3a_static.cpp:

  g++ -std=c++20 -O3 -o build_cli/la3a_static Tools/la3a/la3a_static.cpp Source/models/La3a.cpp
  python3 Tools/la3a/fit_static.py build_cli/la3a_static"""
import subprocess, sys
import numpy as np
from scipy.optimize import minimize

EXE = sys.argv[1] if len(sys.argv) > 1 else 'build_cli/la3a_static'
# R3 is marked 1.3k NOM on the drawing (selected on test): fitted within 0.3-4k
IDX = {'scGainDb': 32, 'drvClipV': 33, 'rLimit': 17}
# the driver's swing is set by the attack (Tools/la3a/NOTES.md): 145 V at the panel; fixed here
FIXED = {'drvClipV': 145.0}
TARGET = {  # input dBm: GR dB
    0: {-28: 0.5, -20: 4.3, -10: 10.2, -5: 14.1, 0: 18.0, 5: 21.4},
    1: {-28: 0.5, -20: 4.3, -10: 12.2, -5: 16.9, 0: 21.7, 5: 27.5},
}


def run(mode, levels, over, pr=100, gain=50, secs=4):
    args = [EXE, str(secs), str(pr), str(gain), str(mode), '1'] + [f'{IDX[k]}={v}' for k, v in over.items()]
    out = subprocess.run(args, input='\n'.join(str(l) for l in levels), capture_output=True, text=True, check=True).stdout
    return {float(r.split()[0]): float(r.split()[1]) for r in out.strip().splitlines()}


def gr_curve(mode, over):
    lv = [-60.0] + sorted(TARGET[mode])
    o = run(mode, lv, over)
    g0 = o[-60.0] + 60.0
    return {l: (l + g0) - o[l] for l in lv[1:]}


def cost(x, verbose=False):
    over = {'scGainDb': x[0], 'rLimit': x[1], **FIXED}
    if x[1] < 300 or x[1] > 4000: return 1e9
    e = 0.0
    for m in (0, 1):
        g = gr_curve(m, over)
        for l, t in TARGET[m].items():
            e += (g[l] - t) ** 2
            if verbose: print(f'  mode {m} in {l:+4.0f}: GR {g[l]:5.1f} (target {t:4.1f})')
    if verbose: print(over, 'rms', np.sqrt(e / 12))
    return e


if __name__ == '__main__':
    x0 = np.array([float(a) for a in sys.argv[2:4]]) if len(sys.argv) > 3 else np.array([48.4, 2010.0])
    cost(x0, True)
    r = minimize(cost, x0, method='Nelder-Mead', options={'xatol': 0.05, 'fatol': 0.01, 'maxiter': 120, 'initial_simplex': [x0, x0 + [2, 0], x0 + [0, 500]]})
    print(r.x, r.fun)
    cost(r.x, True)
