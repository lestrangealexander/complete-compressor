# 1176LN Rev D: design notes

## Sources
- Circuit: main-board netlist of a board copied from UREI's Rev D schematic
  (github.com/dwmclean1/2532-Dual-Compressor `main_board.sch`, extracted to `rev_d_main_board_netlist.txt`);
  ratio board after the mnats Rev D design; values cross-checked against the mnats Rev D v2.2 bill of materials.
- Specs: UA 1176LN manual (reissue of D/E): 45 dB gain, 20 Hz-20 kHz ±1 dB, attack 20-800 µs, release 50 ms-1.1 s,
  ratios 4/8/12/20, THD < 0.5 % 50 Hz-15 kHz limiting, +22 dBm at < 0.5 % THD; Q-bias calibrated for 1.0 dB of
  loss at rest; attack fully CCW = off (reissue).
- Measurements of a vintage Rev D (Austin Moore, PhD thesis, Huddersfield 2017, ch. 5-6): THD, SMPTE IMD, tone bursts.
- UADx 1176LN Rev E in Plugin Doctor (DDMF 2.7.3), read by the owner in December 2026: release, attack, level
  ramps per ratio, frequency response, 100 Hz THD. A cross-check only.

## Circuit, stage by stage (designators as on the UREI schematic)
- Input: 600 ohm attenuator (INPUT) -> input transformer -> R4 270 ohm termination -> R5 27k.
- Gain cell: FET Q1 (2N5457) from the R5 node to its source; the source is AC-coupled by C28 to the R18/R84
  divider in the preamp's emitter, so it carries half the signal ("LN": halves Vds and doubles the cell's
  resistance). The gate gets the control voltage from C22 through R7 2.2M (C6 200p) and a share of the signal
  from the feedback tap N32 (between R15 and the R86 trim) through C9 0.22u and R6 2.2M (C3 200p): at audio
  frequencies the gate sees v(N32)/2. With the source at v/2, R86 ~ 30 ohm puts the gate at 3/4 v, i.e. midway
  along the channel: the cell's even-order distortion cancels (simulated null at R86 = 30-35 ohm).
- Control: the gate takes half of any fast change of C22 at once (C6/C3, R7/R6) and the other half over
  ~1 s ((R6+R7) x C9 = 0.97 s). Sustained compression therefore deepens for about a second, and recovery has a
  fast half and a slow half: this is the programme dependence measured on real units (steady state after
  ~950 ms; return over ~3.5 s at release 7).
- Preamp Q2/Q3/Q14: 26.2 dB with series feedback (R15 6.8k over R85+R86+R18+R84).
- Sidechain: from the preamp output, before OUTPUT. Ratio board: AC ladder R78/R19/R20/R21/R22 (taps 0.166,
  0.364, 0.562, 0.802 for 4, 8, 12, 20) into Q7..Q10 (gain ~10, two outputs in antiphase); a bias ladder
  R58/R61/R62/R63/R64 from the Q-bias wiper to -10 V sets each ratio's rectifier offset (bigger offset with
  more AC gain). The rectifier CR2/CR3 charges C22 0.22u through R54 470 + ATTACK (25k); RELEASE (5M) + R57 270k
  returns C22 to the Q-bias wiper. Release 0.06-1.16 s from the RC, as specified.
- All buttons: shorts both ladders. The Q-bias wiper is pulled ~1.2 V more negative (the FET rests further
  beyond pinch-off: no rest loss, a dead zone before compression), the AC tap becomes 0.456 and the rectifier
  offset small: late, hard, over-shooting compression.
- Line amp Q4/Q5/Q6 (2N3053, class A, ~58 mA), output transformer with collector and emitter windings and a
  feedback winding (R28 27k into Q4's emitter); winding ratios not published - set to meet 45 dB total gain
  and the +22..+26 dBu clipping range.
- Meter: second FET Q11 fed from C22 through R65 3.9M (no halving, no slow half) into the Q12/Q13 bridge.

## Simulation vs the measured Blackface (Moore), ~7 dB of gain reduction, SMPTE IMD
| setting | circuit simulation | measured |
|---|---|---|
| A1 R7 4:1 | 2.23 % | 2.52 % |
| A3 R7 4:1 | 2.21 % | 2.20 % |
| A7 R7 4:1 | 2.15 % | 2.10 % |
| A7 R7 20:1 | 2.61 % | 2.88 % |
| A7 R7 all buttons | 22.4 % | 18.5 % |
| A3 R5 4:1 | 1.67 % | 0.52 % (release taper to check) |

Static ratios from the simulation (above threshold): 4:1 -> 4.8, 8:1 -> 8.5, 12:1 -> 13.6, 20:1 -> 24,
all buttons -> ~15. THD at 1 kHz in compression (20:1, A7 R7) with R86 at its null: 0.21 % (measured 0.16 %).

## The plug-in's model against the circuit
`Source/models/M1176.cpp` implements the same circuit in closed form (cell solved by Newton per sample; C22,
the gate's slow half, the coupling capacitors and C21 integrated per sample). With the simulator's FET
(square law, hard pinch-off) it matches the simulation within 0.1-0.2 dB on every ratio's static curve
(`cmp_static.py`), within ~0.3 dB through a tone burst (`cmp_burst.py`), and on THD/IMD (`cmp_dist.py`).

## Calibration to the measured unit (v1.1)
The simulated circuit (trim at its null; the simulator's square-law FET pinches off sharply) gives 2-3x less
SMPTE IMD than the measured Blackface in the normal modes, a 1 kHz H3 5 dB too low and, between hits, 3-6x
the measured distortion. What was tried (`moore.py` runs Moore's rows through the plug-in, `guard.py` checks
static curves and bursts against a saved version, `study_halves.py` runs the sidechain against part tolerances):
- Sidechain halves: g10/g8 depends mostly on Q10's and Q9's hFE (Q10 runs at about 6.5 mA and its base current
  loads Q9's collector). Monte Carlo, hFE log-uniform 100-400, resistors 1 %/5 %: g10/g8 = 0.91 +/- 0.04
  (5-95 %: 0.85-0.97); the nominal 0.98 needs hFE 400. A gain mismatch raises the normal-mode IMD, but the
  all-buttons IMD with it.
- A DC offset between the rectifier anodes (electrolytic leakage of C19/C20 into the 47k returns, diode Vf
  spread) raises the normal-mode IMD with less effect on all buttons.
- No effect: the coupling capacitors, R52/R53, the swing limits (never reached at 7 dB GR: sidechain peaks
  +/-1.3 V at 4:1, +/-6.5 V at 20:1, +/-4.4 V with all buttons, against +/-13-16 V). The all-buttons tap only
  moves that mode's threshold.
- The ripple IMD is the release current between peaks: it follows the release speed at the operating point,
  so whatever quickens the release raises the IMD (v1.0's timing, R57 420k and the pot 9.5M, takes A3 down to
  1.66 % and all buttons to 11.5 %).
- The 1 kHz H3 depends only on the FET's pinch-off shape (the diode law, R54, the gate low-pass, the line amp,
  the transformers and the clip stages change nothing). The same shape sets the distortion between hits
  (Moore's release-period THD) and the release speed.

Chosen (lowest weighted error over Moore's rows: 8.2 for v1.0, 0.48 now): pinch-off rounded over 0.10 V
(v1.0: 0.03), equal sidechain gains (9.10), an anode offset of 0.09 V (18 % raising Q8's side, the rest
lowering Q10's), the attack parts at their schematic values, and the ratio taps re-centred so that each
ratio's static curve stays within 0.17 dB of v1.0's.

| test (about 7 dB GR) | v1.0 | v1.1 | measured |
|---|---|---|---|
| IMD A1 R7 4:1 | 1.01 % | 2.03 % | 2.52 % |
| IMD A3 R7 4:1 | 1.03 % | 2.16 % | 2.20 % |
| IMD A7 R7 4:1 | 1.08 % | 2.65 % | 2.10 % |
| IMD A3 R5 4:1 | 0.15 % | 0.42 % | 0.52 % |
| IMD A7 R7 20:1 | 1.52 % | 2.16 % | 2.88 % |
| IMD A7 R7 all buttons | 19.2 % | 16.2 % | 18.5 % (Moore: meter out of calibration in this mode) |
| THD 1 kHz, 20:1 A7 R7 | 0.14 % (H2 -60, H3 -63) | 0.21 % (H2 -57, H3 -58) | 0.16 % (H2 -58, H3 -58) |
| THD 50 Hz, same | 1.76 % | 2.56 % | 2.49 % |
| THD between hits, 1 kHz / 50 Hz | 0.32 / 0.34 % | 0.07 / 0.08 % | 0.05 / 0.12 % |

Release: the rounder pinch-off quickens recovery. Tone burst (1 kHz, 0 -> +12 dBu -> 0, A3 R7 4:1,
`cmp_burst.py`), reduction still held after it: at 0.5 s 1.7 dB (circuit simulation 4.0, v1.0 3.2), at 1 s
0.9 (2.6, 1.9), at 2 s 0.3 (1.0, 0.6). The simulation's long tail comes from its idealised FET: the measured
unit's H3 and its distortion between hits can only be met with the rounder pinch-off, and UADx releases as
quickly (below). Not chosen: pinch-off 0.03 V with a gain mismatch (g10 8.94) and a 0.20 V anode offset keeps
v1.0's tail and brings the IMD close, but leaves H3 at -63 dB and the distortion between hits at 0.32/0.34 %.
During a burst the model now holds 0.2-0.5 dB less reduction than v1.0; on hard hits ATTACK 1-4 take about
twice v1.0's time to 63 % (A1 2.3 ms, A3 1.65 ms; A7 unchanged at 0.19 ms).

## Against UADx 1176LN Rev E (Plugin Doctor, the owner's readings, December 2026)
4:1, A3, OUTPUT 24, the meter on GR, unless stated. UADx is a model, not the hardware: it guided only
choices the measured unit leaves open (the attack parts) and confirmed the release.
- Release (1 s at -40, 2 s at -20, 4 s at -40 dBFS, 999 Hz), 63 % recovery at R7 / R4 / R1: UADx 0.10 /
  0.71 / 1.20 s; v1.1 0.13 / 0.90 / 1.41; v1.0 0.21 / 1.26 / 1.84. UADx's steady reduction doesn't change
  with the release setting; ours rises about 0.8 dB at slow settings.
- Attack, same signal, about 4 dB GR, 63 % at A1 / A3 / A7: UADx 7.2 / 4.4 / 1.5 ms; v1.1 5.7 / 4.6 / 2.3;
  v1.0 4.2 / 3.6 / 2.3. Keeping v1.0's attack would have needed the 25k pot at about 13k.
- Thresholds (1 dB GR) relative to 4:1, level ramp: UADx 8:1 +2.8, 12:1 +4.5, 20:1 +6.5, all buttons +1.1 dB;
  v1.1 +1.8, +2.6, +4.0, +0.1. The circuit's spacing is kept. Slopes match within 0.3 dB.
- Frequency response, ATTACK OFF: UADx flat within 0.15 dB from 20 Hz to 20 kHz, -1 dB at about 10 Hz. Ours
  stays flat (a matching low cut would need phase shift or latency).
- 100 Hz THD at 11 dB GR: UADx 2.3 % (H2 -35, H3 -37); v1.1 1.5 % (-40, -40); v1.0 0.73 % (-56, -44).

## Internal trims
- R86 (100 ohm distortion trim): simulated gate share 0.704 + 0.001376 x R86 (null 0.75 at about 34 ohm); it
  moves the preamp gain by 0.1 dB at most, so only the gate share follows it. It stays at NULL (v1.3 took it
  off the faceplate; a host can still automate it); a change glides over about 5 ms.
- Q-bias (R59): set as the loss it gives at rest, as UA's procedure does (1 dB). The model finds the wiper
  position for it, then the bias ladder and the all-buttons bias from there.

## Gain staging (v1.2)
UA's 45 dB through the unit with both knobs up was split between the input stage (kIn) and the line amp
(lineGain) so that the compressor sat behind 0.145 of the input: 4:1 began compressing at about -10 dBu with
INPUT fully up, and heavy compression needed a hot source. UREI's manual gives 1 dB of reduction at -32 dBm
(4:1, INPUT full). v1.2 moves 22 dB of the split ahead of the compressor (kIn 0.145 -> 1.868, lineGain
60.1 -> 4.666, the total unchanged): 4:1 now reaches 1 dB at -32.0 dBu. 8:1, 12:1 and 20:1 reach it at
-30.4, -29.5 and -28.1 dBu (UREI: -27, -26, -25): the circuit's ratios keep their thresholds closer together
than UREI's figures, an open item. At the same drive into the cell nothing changes: the checks shift INPUT
by -22 dB (`IN76_SHIFT`, `D76` in engine_checks.py) and give identical output. Moore's rows, static curves and
bursts are unchanged. What does change: INPUT now drives the preamp and line amp much harder for the same
reduction, so with ATTACK at OFF and INPUT high the amplifiers distort as a driven unit does (2.1 %, H3
-34 dB, at +16 dBu in with INPUT 30 and OUTPUT 18; v1.1 0.015 %). Moore's no-reduction figure is 0.25 % at
knob settings he doesn't give.

## GR meter
Q11 follows C22 (no halving, no slow half) into a transistor bridge. Above its rest voltage the meter reads
the reduction C22 makes (the tracking UA calibrates); below it, with all buttons in (rest ~1.2 V lower), the
cell FET is off but the bridge keeps following C22 and the needle pins to the right, as owners report.

## Frequency response (left flat)
An AC analysis of the circuit with the guessed output transformer gives +1 dB at 20 Hz (a feedback-loop
peak near 10 Hz) and, into a bridging load, +0.6 dB at 20 kHz; into 600 ohm, -0.8 dB. Both depend on the
transformer's unpublished inductances and capacitances, and no measured response of a Rev D was found, so
the response is left flat (UA: 20 Hz-20 kHz, +/-1 dB). The electronics alone are flat to 0.05 dB.

## Numerics (not circuit)
- The cell and amplifiers run once per model sample (4x at ECO and STD, 8x at HQ). The sidechain, rectifier,
  C22 and coupling capacitors run 2 (ECO) or 3 (STD, HQ) times per sample, from a band-limited
  reconstruction of the signal between samples: the input after the transformer is interpolated with a
  16-tap Kaiser-windowed sinc (look-ahead of 7 samples, taken from the model's fixed delay), the cell's
  small-signal gain and nonlinear residual follow parabolas. Without this, the diodes' sharp turn-on folds
  back into the audio band (-57 dB at 15 kHz in all-buttons mode; now -106 dB at STD).
- The gate sees C22 through a 50 kHz low-pass: a ripple component above ~40 kHz can't mix down into the
  audio band in the hardware, only its aliases could here.
- Ratio changes glide between the two button settings over 20 ms, R86 over 5 ms (the hardware would click).
