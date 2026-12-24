# The 33609 — sources, derivations, measurements

## Which 33609
The original "metal knob" 33609 (two 32264-type channels; the 34628 console module is the same circuit): discrete
class A/B BA440 amplifiers and Marinair / St Ives transformers. The /C replaced the amplifiers with the IC-based
BA640 and the transformers with Belclere ones (and a 600 ohm input), the /J followed the /C, the /JD went back to a
discrete (10340) output stage, the /N to Marinair-type transformers. Collectors and Vintage King rate the
original highest (Vintage King, "The History Behind The Neve 33609"; listings of "rev 1, Marinair" units).

## Sources
- Neve circuit diagram EX11475 "Compressor Limiter PCB" (1988, issues C-3), in the AMS Neve 33609/J technical
  handbook 527-149 (barryrudolph.com): the signal path, the bridge, both sidechains, the level marks.
- The same handbook: specifications and Neve's test procedures (limit level, limit ratio, attack, recovery, the
  compress ratio table, distortion maxima).
- UA's Neve Dynamics Collection manual and Dave Berners' "Modeling of the Neve 33609" (2006): the controls and
  their steps, A1 / A2 behaviour (40 ms rising to 1.5 s / 800 ms; 150 ms to 3 s / 1.5 s), the bridge in shunt and
  always forward-biased, the auto release as a second-order filter with a nonlinearity in it.

## Signal path
- T2, then R48 / R49 (47k) into R11 (5k6): 25 dB of pad (the drawing's -6 dB and -31 dB marks). The bridge D14-D17
  across R11, fed with the control current: solved per sample (bracketed Newton on the current split p:
  vd = 2 n Vt atanh p + r_bulk I p + the D14 / D15 difference), the bridge carrying I p. Small signal its
  resistance is 2 n Vt / I.
- n Vt: a single junction's 50 mV at the marked levels would give several % distortion when limiting a +22 dBu
  input, against Neve's 0.45 % maximum; the effective 0.155 V meets it (0.44 %). Either the levels into the
  bridge are lower than the marks or its law is softer; this matches the published figure either way.
- The bend is read with first-order antiderivative anti-aliasing on its residual over the linear part (closed
  form in p), so the signal itself passes undelayed.
- After the bridge: unity to the output at no make-up (the followers, T1, RV1, the BA440, T3); the BA440 meets
  its rails about +26 dBu at the output; GAIN MAKE-UP 0-20 dB in 2 dB steps, only while COMPRESS IN.

## Sidechains
- The law network (R36, RV2, R45, R29, D10) makes the gain reduction close to linear in the control voltage:
  5 dB per volt here, with the bridge current from the exact small-signal relation.
- Limiter: from the amplifier's output, both half-cycles, the threshold detector's gain (100:1 limiting) and its
  swing (20 V at TR12's emitter), C14 10 uF through R28 1k6 (R30 1k6 alongside on FAST). Attack, a 10 dB step at
  +10 dBu: 2.2 ms FAST, 4.2 ms slow (Neve: 2 and 4 ms +-1).
- Compressor: from RV1, one half-cycle (TR5), the ratio network as a logarithmic law with a 1 dB soft knee,
  C13 10 uF through R31 560R. The ratio positions use the slopes of Neve's test (6.5, 5, 3.5, 2.5, 1.5 dB more out
  for 10 dB more in): 1.54, 2, 2.86, 4, 6.67 to 1.
- Recovery: the fixed positions as RC time constants; A1 / A2 as a second capacitor (4x the first) sharing its
  charge, which drains slowly: fast after short peaks, slow after sustained reduction.
- Numerics: both sidechains run in 2 / 4 / 6 sub-steps per sample (ECO / STD / HQ) on a centred quintic through
  the last six samples, the limiter's detector and both capacitors' one-way charging read with first-order
  ADAA, the detectors' DC amplifiers band-limited at 10 kHz, the control voltage into the bridge through an
  8 kHz low-pass. The switches glide over a few ms (no clicks).

## Measured (Tests/engine_checks.py allnv, Tools/33609/n33609_probe.cpp)
- Ratio test: 6.91, 5.49, 3.99, 2.96, 1.88 dB. Limit ratio 0.07 dB (+10 to +20 dBu in), +8.08 dBu out at +20 in.
- THD: 0.001 % both out at +9 dBu, 0.068 % compressing 6:1, 0.43 % limiting +22 dBu.
- Response 20 Hz -0.03 dB, 20 kHz -0.05 dB.

- Alias (44.1 / 48 kHz): ECO -94 / -92, STD -110 / -100, HQ -137 / -123 dB.
- CPU, one stereo instance at 48 kHz with both sections working: about 19 % ECO, 25-30 % STD, 70 % HQ of one core.

## The limiter's THRESHOLD below the unit's (v1.3.2, not hardware)
The unit's lowest limiter threshold is +4 dBu (position 1), and its limiter listens after the compressor and
GAIN, so behind a compressor working hard it hardly limits (on programme: limiter alone at +4 took 6.1 dB mean,
9.3 dB 95th percentile; behind the compressor at -20 dBu 6:1 it added nothing). The plug-in extends the stepped
control down to -14 dBu (positions -35..0, 0.5 dB a step): the same circuit with the threshold detector's
reference lowered. Positions 1..23 are untouched (bit-identical to v1.3.1).

Why -14 and not lower (1 kHz tone, 2 s, output re threshold and GR ripple, A1 / 800 ms / A2):
- -14 dBu: within +0.1 dB from 2 to 26 dB over, ripple at most 1.1 dB, on every recovery.
- -16 dBu: 2 dB over, 800 ms: output 10 dB under the threshold with 19 dB of ripple (it hunts); A1 7 dB.
- -18 / -20 dBu: worse. At low signal the bridge takes more reduction per control volt than the detector's
  DC amplifier was built for, so the loop overshoots. Scaling the detector's swing and gain with the
  threshold (tried: (thr / +4 dBu)^0.75) steadies it but softens the limiting (+8.3 dB at 20 over at -20) and
  takes less on programme at -20 than at -10, so it was dropped.

On programme (mean / 95th percentile GR): limiter alone at -14: 20.0 / 25.2 dB; compressor -20 6:1 alone
18.5 / 22.8, with the limiter at -14 20.0 / 25.2, and with GAIN +10 28.9 / 35.0. The larger control voltage
drives the bridge, so the two don't add: the limiter takes over where it asks for more.

## Aliasing across the band (v1.3.3)
A sweep of tones from 1 to 19.5 kHz (the checks now hold 16 per rate, read after settling) found the limiter at
-84 dB at STD and -83 at ECO on some tones (14.2 kHz, 6-20 dB of limiting), where the 5 / 10 / 15 kHz checks read
-110: sidebands a few hundred Hz from the tone. The detector's threshold switches hard (G = 2000), and near a peak,
where the signal is flat, a straight line between sub-steps misplaces the moment it crosses; the error repeats
with the tone against the sub-step rate (e.g. 14215 Hz x 54 against 768 kHz: 390 Hz). More sub-steps fixed it
(6 at STD: -101) at about +20 % CPU; instead, while the detector conducts (the signal over 98 % of the threshold),
each sub-step is read in four pieces of the same quintic. Now ECO -102, STD -113, HQ -139 across the sweep; Neve's
figures unchanged (limit level +8.09 dBu, ratios as before); CPU unchanged within the measurement's noise.
