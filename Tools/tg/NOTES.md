# TG (Chandler Limited TG12413 Zener Limiter) — research notes

The plugin's TG is the Chandler Limited EMI TG12413 Zener Limiter (Wade Goeke), minus its sidechain filter
(the plugin's own SC HPF covers it). Chandler's unit follows EMI's RS168 Zener Limiter (1966/68), the
TG12345 console channel limiter (1968/69) and the TG12413 mastering console (1974).

## Sources

- Chandler Limited, *TG12413 Zener Limiter* manual (mirror: api.meleven.de, SEA distribution).
- Mix, *Field Test: Chandler Limited TG12413 Zener Limiter* (Michael Cooper).
- Tape Op review (#59).
- EMI drawing TG12413 D101, *Compressor/Limiter* (the circuit diagram, with every value): in *EMI TG
  Schematics*, John Leimseider archive (archive.org, JL11440), page 6; page 7 is the board's layout.
- EMI, *TG12413 Compressor/Limiter* circuit description, section 2.3 of the TG12410 handbook
  (TG12413_DESCR.pdf, mirrored at ladislavbrezovnik.com/diy/TG12413).
- EMI TG12345 Mk II handbook, section 12.22 (the console channel's version, drawing CE226; text only).
- Chandler brochure (zener-limiter-brochure.pdf); Softube's manual for its Chandler-licensed plug-in (same
  text as Chandler's).

## Controls (Chandler manual)

- INPUT: 21-position audio-taper switch (no threshold control: INPUT drives the limiter).
- Input gain/impedance toggle: HIGH, 300 ohm (like the RS168 prototype's "Vanderlism" setting); LOW, 1200 ohm,
  closer to the TG12345 console input, still hotter than the TG12413's unity-gain input. The brochure: "drives
  the input circuit at +6 or +12 dB"; the manual: "the high gain setting is 12 dB higher". The impedances settle
  it: a quarter of the primary impedance is twice the step-up, 6 dB. So LOW = +6 dB and HIGH = +12 dB over the
  TG12413's unity input; HIGH is 6 dB over LOW.
- OUTPUT: 21 positions, -10 to +10 dB in 1 dB steps.
- Modes: COMP 1 (2:1, slower time constants, modelled on the Altec 436 / RS124), COMP 2 (COMP 1's curve with
  LIMIT-like faster release; new), LIMIT (much faster, modelled on the Fairchild 660; EMI's original).
- THD toggle: disengages the limiter's threshold; the signal still runs through the whole audio path and
  sidechain; about 2 % THD at unity input with INPUT at full, about 5 % at +4 to +5 dB (panel: "THD .04 %"
  and "2 %").
- Sidechain filter: OUT, 30, 90, 150, 300 Hz (left out of the plugin's TG).
- Stereo/mono link; full bypass; VU meters reading gain reduction.

Attack, 11 positions (position 2 is the original, white):

| mode | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| LIMIT (ms) | 5 | 8 | 12 | 18 | 25 | 37 | 50 | 62 | 75 | 87 | 100 |
| COMP 2 (ms) | 10 | 16 | 24 | 36 | 50 | 75 | 100 | 125 | 150 | 175 | 200 |
| COMP 1 (ms) | 28 | 47 | 68 | 100 | 125 | 210 | 285 | 350 | 425 | 495 | 570 |

Release, 21 positions (the original six are white; the manual's numbering puts them among the 21):

- LIMIT: 10, 25, 50, 65, 75, 100, 125, 150, 200, 250, 300, 350, 400, 450, 500, 625, 750 ms, 1, 1.25, 1.5, 2 s
- COMP 2: 20, 50, 100, 130, 150, 200, 250, 300, 400, 500, 600, 700, 800, 900 ms, 1, 1.25, 1.5, 2, 2.5, 3, 4 s
- COMP 1: 60, 125, 250, 375, 425, 545, 700, 850 ms, 1, 1.2, 1.6, 2, 2.25, 2.5, 2.8, 3.5, 4.25, 5, 7.1, 8.5, 10 s

(The fastest settings suit the COMP modes; hard limiting on them can cause artifacts.)

## Character (reviews)

Gain-control element: four zener diodes across the limiter's input circuit; their logarithmic compression
response and saturation give the unit its personality. Coloured, aggressive, vintage; COMP 1/2 big on bass
and kick; LIMIT "tappy"; THD mode adds growl and presence; pumping audible on vocals and mixes.

## The EMI circuit (TG12345 Mk II handbook, section 12.22 "Limiter", drawing CE226)

Read from the handbook's text (manualslib, pages 62–64). The limiter is either a 2:1 compressor or a limiter
with up to 20 dB of compression or limiting.

- Input: C1 into VT1/VT2, a direct-coupled pair with direct-coupled feedback: 14 dB of gain; 20 kΩ input
  (R1, R2, R3; VT1's base at about −16 V).
- VT3, an emitter follower, drives VT6; **VT5/VT6 are a long-tailed pair whose tail is VT24's collector (the
  control current)**. Two zener diodes in each collector. "Zener diodes have the property that their
  impedance is approximately a logarithmic function of the current": each transistor's voltage gain is the
  ratio of its two zeners' impedance to its emitter resistor (R10 or R20), and the zeners' impedance is set
  by the control current. The signal is push-pull at the collectors, the control push-push; matched pairs
  (D1/D3, D2/D4) and balancing presets (AOT7–10, R19) keep the control out of the push-pull signal.
  VT5's base is fed from an emitter follower matched to VT3 (temperature balance); C5 keeps signal off it.
- VT7/VT8, a long-tailed pair (tail VT9): +7 dB for the push-pull signal, rejects the push-push.
- VT10/VT11: d.c.-coupled unity-gain output, through C8.
- Control chain (from after the gain element: a feedback limiter): VT12/VT13, push-pull, +9 dB, direct-coupled
  from VT7/VT8 → a.c. coupled to VT15/VT16 (bases referenced to −13.3 V by VT14), a long-tailed push-pull
  pair whose collectors feed VT17 through D6 and D7 (full-wave): a **back-off** (threshold) — nothing reaches
  VT17's emitter until the signal exceeds a set level. COMPRESS needs less back-off: the switch shorts part of
  the tail resistance (R41, AOT5, AOT6), raising VT15/16's current.
- VT18/VT19, a d.c.-coupled virtual-earth amplifier: COMPRESS about 3 dB (R46/R44); LIMIT shunts R45 with D8,
  D9, D10 in series across R44, about 20 dB, the diodes rounding the knee.
- VT19's emitter charges C12 through D11 and R50: **attack about 8 ms** ("found to be the optimum"). C12
  discharges through the recovery switch (B247A): **0.1, 0.25, 0.5, 1, 2, 5 s**.
- C12's voltage → VT21/VT22 (unity, 1 mA set by VT23) → VT24: **0.21 mA of control current per control volt**
  (R54 ∥ R55 = 4.7 kΩ). In the overload region VT25 (base at −6.7 V) conducts and adds R60: about **1.2 mA per
  volt**, "minimising distortion in the 8 dB overload region"; in COMPRESS the overload region acts as a
  limiter.
- The control current also runs through the meter (A49), calibrated 0–20 dB of gain reduction; the red band
  above 0 covers 3 dB of the 8 dB overload margin before clipping. THD at 1 kHz: about 0.5 % in the overload
  margin, normally under 0.2 %.
- HOLD (10 kΩ linear, coaxial with recovery): sets a potential below which the control voltage can't fall
  (the minimum reduction); C12 discharges exponentially toward it. Not on Chandler's unit.
- Gang: two channels' control terminals joined, the higher control voltage controls both.

What follows for the model: gain = Z_zener(I/2 ± i) / R_E per side. With a log law (V ≈ n Vt ln I) the
push-pull output is ∝ atanh(2i/I): linear while the signal current i is small against the control current I
(heavy reduction: I large), expanding and then cutting off as i nears I/2 — at rest (I small) a hot input
overloads the zeners, which is Chandler's THD mode (limiter disengaged, "the zeners overload progressively").
Still needed: zener type and R_E (the standing current, the law's slope), the back-off levels.


## The TG12413 (drawing TG12413 D101 and its description): what the model is built from

Chandler doesn't publish its circuit; it says the unit borrows from the RS168 and the TG12345 strip. The
TG12413 drawing is the complete EMI circuit of this limiter, with values, and its description matches it
part for part, so the model is the TG12413 board with Chandler's controls around it.

Supplies +20 V, 0 V, -20 V (regulated from +-28 V); the line amplifier on +28 V.

**Input.** Terminal 5 -> L pad R78 7k5 / R79 3k9 (about -10 dB), with C24 150 pF + R80 20k across R78 ("a small
amount of frequency characteristic correction at the top of the audio band") -> C1 4.7 uF -> VT1 (BCY71, PNP
emitter follower, R1 20k; base biased by R4/R5 56k from the R15/R8/R9/R7 chain, about +6.2 V; C25 220 pF to
ground) -> VT6's base. Computed: -10.09 dB at DC; +0.08 dB at 10 kHz, +0.29 dB at 20 kHz, +1 dB at 60-80 kHz.

**Gain cell.** VT5/VT6 (BC109) long-tailed pair, R19 and R21 3k9 from each emitter to the tail, which is the
collector of VT24 (the control current), through the meter (terminals 34/35, D5 OA202 and C7 330 uF across it).
VT5's base: VT4, a matching follower whose base C5 4.7 uF grounds for signal. Each collector: two **HS2051**
zeners (5.1 V, 5 %, DO-7; matched pairs D1/D3 and D2/D4) to +20 V, through R16 24 ohm on one side and AOT8 ||
AOT10 on the other (matching at high current). Voltage gain of each side: the two zeners' impedance over R19
(or R21). Push-pull signal, push-push control; VT8/VT10 (BC109, R22/R25 7k5, R23/R26 3k3, tail VT9 with R27
12k) take the difference: +7 dB re one collector (7.5k x 2 / 6.6k = 2.25). VT11/VT12 unity pair (C8, C26 100 pF)
-> C9 10 uF -> OUTPUT S3 (+-10 dB in 1 dB steps, 32k1 in all) -> virtual-earth line amplifier VT25, VT26, VT28
(2N4910), VT29 (2N4898; R65 51k with C21 33 pF), +14 dB at S3's centre -> C23 470 uF -> out.

The cell's law. With a zener's log law V = nVt ln(1 + Iz/Is) and h = I/2, u = 2i/I:
- input side: v(VT6 base) = 7.8k h u + 2 Vt atanh u (R19 + R21, and the pair's junctions);
- output side, per collector: V(h(1+u)) - V(h(1-u)) = 2 nVt atanh u + 2 rs h u.
Small-signal gain (2 nVt + 2 rs h) / (7.8k h + 2 Vt): inversely as the control current. At large u the output
side expands (atanh) while the input side compresses a little (the junctions): a sine is "triangulated"
(Chandler), and it doesn't clip.

nVt: a 5.1 V zener at 0.05-1 mA is soft (datasheets give r_z about 0.2-0.5 V / I_z), so nVt = 0.25 V; bulk
rs about 10 ohm.

**Control chain.** VT8/VT10's collectors -> VT2/VT3 (BCY71, R2/R10 10k, R6 22k, R3/R11 20k; "about 9 dB") ->
C2/C6 1 uF -> VT13/VT14 (BC109, hFE matched; bases to -13.3 V from VT7 through R24/R28 51k; emitters R30/R37 1k;
tail R31 2k + R32 820 to -20 V; collectors R29/R36 15k to +20 V) -> D6/D7 (OA202) to VT15 (BCY71, follower) ->
R38 27k into VT16/VT17 (virtual earth at VT16's base, about +0.6 V; R41 39k feedback; R40 150k) -> D11 -> R47
8k2 -> C18 1 uF (+ C10 4.7 uF in COMPRESS).
- Back-off: VT15 conducts only when the lower collector falls below about -0.6 V. Computed rest collectors:
  LIMIT 6.85 V (tail 2.82k: 1.77 mA), COMPRESS 2.45 V (S1 shorts R32: 2.35 mA). So the collector swing must
  pass 7.45 V (LIMIT) or 3.05 V (COMPRESS). Collector swing per volt at VT13/14's bases: 15k / (2k + 2 re) =
  14.6; from one cell collector: 2.25 x 2.82 x 14.6 = 92.6. LIMIT threshold: 80 mV peak per collector (0.9 V
  peak at the output, S3 at 0); COMPRESS 33 mV, 7.6 dB lower.
- VE amplifier: R41/R38 = 1.44 (3 dB); LIMIT adds R39 3k9 + D8-D10 across R38: about 11.4 (21 dB) once the
  three diodes conduct (the soft knee).
- Detector: C18 charges through D11 + R47 (8.2 ms LIMIT, 47 ms COMPRESS) and discharges through the recovery
  switch S2 (R1 47k, R2 47k, R3 130k, R4 220k, R5 470k, R6 1M3 in a chain: 47k ... 2.21M, i.e. 0.05-2 s with
  1 uF; 0.25-10 s with 5.7 uF) to the HOLD slider (RV1 10k, 0 to about +10 V, through R63 6k2 from the
  decoupled +20 V; D12 to the D11/R47 junction).
- C18 -> VT20/VT21 (unity) -> VT23 (1 mA; collector about -14 V) -> VT24: emitter R64 6k2 to -20 V || R68 20k
  to 0 V (Thevenin -15.27 V, 4.73k): **0.21 mA per control volt**. VT27 (BCY34; base -6.7 V from R71 12k / R72
  24k) switches R69 1k in when VT24's emitter passes -6.1 V: **1.2 mA per volt** above about 1.94 mA.
- VT24 saturates when its collector (the tail: VT6's emitter, about 6.15 V less 1.95k x I, less the meter's
  half volt) meets its emitter: about 4.7 mA, 7.8 dB of current past the knee. EMI: "an 8 dB overload margin
  before peak clipping occurs" (the meter's red band above -10 covers 3 dB of it).
- Meter: decibels of gain, -10 (top) to +10, the overload region red; "the Hold control should never be set so as
  to allow the meter to enter the lower red band" (below +10: the zeners at too little current distort).
- So the normal range is 20 dB of gain from the meter's +10 to its -10 (the knee, 1.94 mA): with the zener law,
  +10 is at about 0.175 mA. The model's rest current (Chandler has no HOLD) is that +10 point: the most range
  EMI allows. Then up to 8 dB more in the overload region.
- Distortion (EMI): under 0.2 % at 1 kHz in the normal range, about 0.5 % in the overload margin. With nVt =
  0.25 V the cell at the LIMIT threshold runs at u = 0.16: 0.2 %.
- COMPRESS is 2:1 from the circuit itself: the control voltage grows in proportion to the output, the gain
  falls in inverse proportion to the control current, so output^2 goes as input. With the back-off the curve
  is steeper near its knee and approaches 2:1 above it.

**Chandler's controls on this.**
- INPUT: an attenuator ahead of the board (fripholm: Chandler's input and output controls are pure
  attenuators). Taper: the INPUT dial's THD marks (".04 %" at 7, "2 %" at 11, the 21 positions numbered at every
  other one) are 8 positions apart, and THD goes as the level squared: 17 dB, about 2 dB a step at the top.
  Model: 0 dB down to -20 dB in 2 dB steps, then 3 dB steps to -50 dB.
- OUTPUT: S3 itself (+-10 dB, 1 dB steps).
- ATTACK and RELEASE: Chandler's tables are the detector's RC products (position 2 of LIMIT = R47 x C18, 8 ms;
  COMP 1's 47 ms = R47 x (C18 + C10); COMP 1's times are about 5.7x LIMIT's, COMP 2's 2x). LIMIT's white release
  positions 3, 6, 10, 15, 18, 21 are EMI's 50, 100, 250, 500 ms, 1 and 2 s.
- COMP 1 and COMP 2: EMI's COMPRESS (back-off and VE gain), with their own timing; LIMIT: EMI's LIMIT.
- THD: "disengages the limiter threshold so the channel stops limiting": the model disconnects VT15 from the VE
  amplifier, so the control voltage rests and the cell runs at its rest current. Calibration: 2 % THD at 1 kHz,
  0 dBu in ("unity"), INPUT full, LOW. The model then gives about 6-7 % at +4.5 dB (Chandler: "around 5 %") and
  0.04 % 16 dB down (the dial's ".04 %").
- Input gain toggle: LOW as calibrated; HIGH 6 dB more.
- LINK: EMI's gang: both detectors charge from the higher control voltage.

## Choices in the model (Source/models/Tg.*)

- nVt = 0.35 V (about 0.8 V a decade): the soft end of a 5.1 V zener at 0.1-2 mA, and the value that gives EMI's
  distortion figures together: 0.14-0.21 % while limiting up to 20 dB (EMI: normally under 0.2 %) and 0.5 % in
  the overload margin (EMI: about 0.5 %). 0.25 V gave 0.22-0.34 %.
- Bulk resistance 10 ohm; saturation current 1e-12 A (about 4.6 V at 0.1 mA); the pairs 0.6 % apart in slope
  (a trace of second harmonic, about -80 dB). The push-push control voltage is taken as trimmed out (EMI's AOT
  trims): a thump from it would follow every gain change and, under auto gain, be made up with the signal.
- The rest current is the meter's +10 (20 dB of gain above the knee): 0.177 mA. The HOLD control (EMI) is at the
  bottom; Chandler has none.
- LOW drive: 0.46 dB over EMI's board input (calibrated to 2 % in THD mode at 0 dBu, INPUT full). HIGH: 6 dB more.
  With these, LIMIT starts at about -12 dBu in with INPUT full and LOW; the limited output is about 0 dBu at
  OUTPUT 0 (EMI's line level); at rest the unit gains about +11 dB at INPUT full and about unity at INPUT 15
  (the default).
- The line amplifier swings about +12 / -11 V (class A); VT8 / VT10 run out of tail current at about 2.7 V per
  collector.
- Numerics: the cell's implicit equation (the input side's junctions) is solved every sample by Newton inside a
  bracket (a plain Newton step from the saturated side overshoots and can stay there: found by the knob sweep, an
  output stuck at the line amplifier's rail). The detector runs in sub-steps (ECO 2, STD 3, HQ 3) on a parabola
  through its last three samples, with each sub-step's charge of C18 read with first-order antiderivative
  anti-aliasing: in LIMIT the charge comes in pulses a few microseconds wide at the signal's peaks, and their
  timing between samples matters or the ripple they leave on the gain folds back (a 15 kHz tone aliased at -92 dB
  without it). The control current reaches the cell through a 20 kHz low-pass at the sub-step rate. The model runs
  at 176.4 kHz even at ECO: at 88.2 kHz the cell's third harmonic of a 15 kHz tone folds into the detector.

## Measured (Tests/engine_checks.py alltg, Tools/tg/tg_static.cpp)

- THD mode, 1 kHz, INPUT full, LOW: 0.046 % at -16 dBu, 0.18 % at -10, 0.75 % at -4, 2.0 % at 0 dBu, 6.1 % at +4,
  7.2 % at +4.5 (Chandler: around 5 %); INPUT 13 (the dial's 7) at 0 dBu: 0.045 %.
- LIMIT (INPUT full, release 250 ms): 5.5-19.7 dB of limiting, THD 0.14-0.21 %; the output rises 1.7 dB while the
  reduction goes from 9 to 27 dB. COMP 1: slopes 3.0:1 and 2.5:1 inside the normal range, 3.3:1 in the overload
  region.
- Timing, a 10 dB step: LIMIT at attack 2 (8 ms) settles 90 % in 3.4 ms; half recovered in 220 ms at release 10
  (250 ms), 880 ms at 18 (1 s).
- Frequency response with no reduction: -0.03 dB at 20 Hz, -0.11 dB at 20 kHz.
- Aliasing (worst non-harmonic, 5-15 kHz tones, 5-19 dB of reduction): ECO -109 dB, STD -109 dB, HQ -143 dB at
  44.1 kHz.
