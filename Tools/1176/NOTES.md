# 1176LN Rev D: design notes

## Sources
- Circuit: main-board netlist of a board copied from UREI's Rev D schematic
  (github.com/dwmclean1/2532-Dual-Compressor `main_board.sch`, extracted to `rev_d_main_board_netlist.txt`);
  ratio board after the mnats Rev D design; values cross-checked against the mnats Rev D v2.2 bill of materials.
- Specs: UA 1176LN manual (reissue of D/E): 45 dB gain, 20 Hz-20 kHz ±1 dB, attack 20-800 µs, release 50 ms-1.1 s,
  ratios 4/8/12/20, THD < 0.5 % 50 Hz-15 kHz limiting, +22 dBm at < 0.5 % THD; Q-bias calibrated for 1.0 dB of
  loss at rest; attack fully CCW = off (reissue).
- Measurements of a vintage Rev D (Austin Moore, PhD thesis, Huddersfield 2017, ch. 5-6): THD, SMPTE IMD, tone bursts.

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

## Calibration to the measured unit
The simulated circuit (trim at its null) gives 2-3x less SMPTE IMD than the measured Blackface in the normal
modes while matching its ratio pattern (release 5 vs 7). Pushing the trim off its null raises the 1 kHz H2
far above the measured -58 dB; a stronger FET changes little (ripple x slope stays constant). A real JFET's
soft pinch-off (subthreshold conduction) raises the IMD towards the measurements, but it also flattens the
gain law near rest, which shortens the release tail that the circuit (and the measured tone bursts) show.
Rounding over 0.12 V matched the IMD best but cut the tail at 3.5 s from 4.0 to 1.4 dB; 0.03 V balances the
two. With it (`cmp_dist.py`, `cmp_burst.py`, `cmp_static.py` with the default tuning):

| test (≈7 dB GR) | model | measured |
|---|---|---|
| THD 1 kHz, 20:1 A7 R7 | 0.13 % (H2 -60, H3 -64) | 0.16 % (H2 -58, H3 -58) |
| THD 50 Hz, same | 1.7 % | 2.5 % |
| IMD A1 R7 4:1 | 1.0 % | 2.5 % |
| IMD A3 R5 4:1 | 0.16 % | 0.52 % |
| IMD A3 R7 4:1 | 1.0 % | 2.2 % |
| IMD A7 R7 4:1 | 1.1 % | 2.1 % |
| IMD A7 R7 20:1 | 1.5 % | 2.9 % |
| IMD A7 R7 all buttons | 19 % | 18.5 % |

Tone burst (1 kHz, 0 -> +12 dBu -> 0, A3 R7 4:1), extra gain reduction against the circuit: within 0.3 dB
from the first 2 ms to the end of the burst; on release 0.5-0.75 dB less between 50 ms and 1 s after it,
then converging. Static curves: within 0.4 dB at each ratio's knee, 0.15 dB elsewhere.

## Internal trims
- R86 (100 ohm distortion trim): simulated gate share 0.704 + 0.001376 x R86 (null 0.75 at about 34 ohm); it
  moves the preamp gain by 0.1 dB at most, so only the gate share follows it. ADV shows it in ohms (NULL at
  the null); a change glides over about 5 ms.
- Q-bias (R59): set as the loss it gives at rest, as UA's procedure does (1 dB). The model finds the wiper
  position for it, then the bias ladder and the all-buttons bias from there.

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
