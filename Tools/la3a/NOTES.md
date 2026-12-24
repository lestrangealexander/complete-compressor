# LA-3A — research notes

Sources (primary first):

- UREI *Instruction Manual, Leveling Amplifier Model LA-3A* (Universal Audio / Teletronix / UREI), with
  schematic C/1186 rev E (4-14-70), Figure 1 (typical GR plot), Figure 2 (limiter block diagram) and the
  hand-drawn *LA-3A typical GR curves* (compress and limit, 50 dB position, 3/2/71). Read from the scan at
  steampoweredradio.com (pages 6–18).
- Teletronix LA-3A spec sheet (barryrudolph.com recall manuals).
- Secondary cross-check only (not copied): the LiveWDF project's LA-3A netlist (AGPL; values read from the
  same drawing, rev E). Where it and the drawing differ, the drawing wins.

## Topology (Figure 2 and the drawing)

Input → (rear 30/50 dB switch: an H pad, R41 510 Ω + R42 510 Ω series, R43 130 Ω shunt, in at 30 dB) →
input transformer T1 (UREI B11178, 600 Ω to a high-impedance winding) → **optical attenuator**: R1 68 kΩ
series (C15 100 pF across it), the T4B's audio photocell shunting the junction; COMPRESS/LIMIT switches
R3 1.3 kΩ (nominal) → GAIN pot R4 100 kΩ (front panel) → R5 3.3 kΩ, C1 0.22 µF → the output amplifier →
C5 400 µF → output transformer T2 (UREI B11148) → 600 Ω out.

The detector is taken **after the attenuator** (feedback topology, as the LA-2A): the junction feeds the
PEAK REDUCTION pot R21 100 kΩ → C6 0.0047 µF → GR pre-amp Q7 (2N5089) → Q8 (2N3417 or 2N3391) emitter
follower → STEREO ADJ R31 10 kΩ (rear) → GR output amplifier (Q10 2N3417/2N3391, Q9 2N3053 / Q11 2N4037
complementary followers) → C9 80 µF → T4 (UREI B11184, step-up autotransformer, taps marked .31, 2.5, 5) →
the T4B's electroluminescent panel. The GR pre-amp's output is also the stereo interconnection (terminals
3 and 4 tie two units' control voltages).

- C6 into Q7's base (R25 4.7 MΩ, R26 1 MΩ bias): the detector's own high-pass, in the tens of Hz.
- Q7: collector load R27 33 kΩ; emitter R28 10 kΩ (rear HF contour; the manual calls the control R29) with
  its wiper to R29 1.5 kΩ + C7 0.0047 µF to ground. Flat at one end; at full clockwise about 10 dB more
  reduction at 15 kHz than below 1 kHz ("low frequencies are not affected because of the high reactance of C7").
- Q10 stage: R32 1.8 kΩ in, C8 10 µF, R33 2.2 kΩ, R35 68 kΩ (bias), R37 220 kΩ + C13 0.01 µF feedback from
  the transformer, R34 4.7 kΩ collector load. Its swing is set by the +27 V supply (Q12 2N3053 with CR7, a
  1N971B 27 V zener).
- Meter: the T4B's second photocell (pins 6–5) with R22 47 kΩ, R23 250 kΩ (GR zero, near the meter),
  R13 68 kΩ, R36 3.9 kΩ; switch GR / OUTPUT (0 VU = +4 dBm).

Output amplifier (rev E): Q1/Q2 2N5089 differential pair (tail R10 180 kΩ; R8 68 kΩ, R9 4.7 kΩ loads;
R6 220 kΩ from R7 500 kΩ bias trim, "12–13 V at TP-1", C2 1 µF), Q3 2N5087 (R11 10 kΩ), Q4 2N5087 driver
(R17 100 Ω), CR1/CR2 1N4003 bias diodes, Q5 2N3053 / Q6 2N4037 complementary output, R18/R19 4.3 Ω,
R16 1.2 kΩ, C4 12 pF + R15 1 kΩ (compensation), feedback R14 220 kΩ to Q2 with R12 5.1 kΩ + C3 10 µF to
ground (≈ 33 dB closed loop), C14 220 pF / R44 15 kΩ. R20 2.4 kΩ at the transformer. Single +27 V rail,
the output at half supply.

## Specifications

| | UREI manual | Teletronix sheet |
|---|---|---|
| gain | 30 or 50 dB ±1 (rear switch: the 30 dB position puts the pad in) | same |
| max input | | +20 dBm (30 dB), 0 dBm (50 dB) |
| output | +20 dBm nominal, +27 dBm peaks | +24 dBm, +27 dBm on peaks |
| THD | < 0.35 % at +24 dBm | < 0.5 % 30 Hz–20 kHz; 50 Hz at 15 dB GR with predominant LF ≤ 0.7 %; typical < 0.3 % at 20 dB GR |
| response | ±0.5 dB 20 Hz–20 kHz | ±1 dB |
| attack | 1.5 ms or less | < 250 µs to 0.5 ms, depending on material |
| release | ~60 ms to 50 %, then 1–15 s to full (text); 0.5–5 s (spec table) | 0.5–5 s depending on the peak's duration |
| GR | over 40 dB | |
| threshold | | −10 dBm (30 dB), −30 dBm (50 dB) |
| impedance | 600 Ω floating in and out | output: damping factor 8 |

Static curves (50 dB position): Figure 1 breaks away at −30 dBm in (0 dBm out), +4.5 dBm out at −20 in, then
flat at about +5.7 dBm out up to +2.5 dBm in ("the input increases an additional 20 dB, but the output
increases less than 1 dB"). The hand-drawn curves (3/2/71), from the 1:1 line −35 dBm in → −5 out: they
leave it near −28 dBm in; at −20 in both reach about +5.7 out; COMPRESS then +9.8 (−10 in), +10.9 (−5),
+12 (0), +13.6 (+5); LIMIT +7.8 (−10), +8.1 (−5), +8.3 (0), +7.5 (+5).

## The model (Source/models/La3a.*) and what was fitted or chosen

- Circuit-derived: the pad, R2, R1 with C15, the two pots on the attenuator, R3 in LIMIT, C6, the HF contour
  network (R28, R29, C7: up to +17.7 dB in Q7's gain at the top), C13 with R37 (the lamp driver's shelf),
  the +27 V rail (the amplifier's swing, a little sooner below the half-supply point than above).
- The T4B: the LA2A's fitted cell (same part): light-to-conductance law and dynamics unchanged.
- Gain: 50 dB at GAIN fully up with the pad out (UREI 50 ±1), 30 dB with it in; the amplifier's closed loop
  is scaled to give it (the input transformer's ratio is not on the drawing; 1:10 assumed).
- Output: the transformer's ratio set so the swing reaches +27 dBm on peaks (UREI); at +24 dBm the model
  measures 0.03 % THD (UREI: under 0.35 %). Response with the cell dark: −0.09 dB at 15 kHz, −0.27 at 20 kHz.
- Fitted to the hand-drawn curves (Tools/la3a/fit_static.py; PEAK REDUCTION fully up, 50 dB position):
  the sidechain's gain to the panel 48.29 dB and R3 2.93 kΩ (drawn as 1.3k NOM, a value selected on test),
  0.32 dB rms over both curves.
- The lamp driver's swing at the panel (145 V peak) is set by the attack: a 4 dB step takes 4.5–5 ms to 90 %,
  10 dB steps 0.5 ms, 17 dB 1.5 ms ("1.5 ms or less"; slower for small transients, faster for big ones);
  higher swings overshoot (the cell is lit far past what the loop needs before it can answer).
- Release, from the cell: half the reduction back in ~45 ms, the rest over 1–4 s after 2 s of compression
  (longer after long compression), as UREI's "60 ms to 50 %, then 1 to 15 s".
- HF contour fully up: +7.4 dB more reduction at 15 kHz than at 1 kHz at 3 dB of reduction (UREI: about 10).
- Open: Teletronix's 50 Hz figure (under 0.7 % at 15 dB of reduction, "with predominant low-frequency
  energy"). A steady 50 Hz tone alone gives 2.9 % at 11 dB in the model (the LA2A's cell gives the same): the
  panel's light ripples fully at 100 Hz and the cell follows part of it. Slowing the light to meet the figure
  with a single tone (about 15 ms of persistence) makes the attack 10 ms, against UREI's 1.5 ms, so the
  attack was kept; programme fills the ripple in. To revisit with the LA2A's cell (same part).

## Aliasing across the band (v1.3.3)
A sweep of tones from 1 to 19.5 kHz found sidebands tens of Hz from low tones (-67 dB at ECO, -79 STD, -86 HQ, PR
100 into LIMIT): the cell's attack and release switch with the lamp's ripple, and stepped at the control rate
(12 / 24 / 48 kHz) that switching folded the ripple's harmonics down (e.g. 2 x 1849 Hz x 13 against 48 kHz: 74 Hz).
The cell now runs every sample, blends attack and release over 2 % of its level (a hard switch makes harmonics
that fold back at the model's rate too), and the divider takes its conductance averaged over each control step;
the lamp driver's power is read with ADAA over two half-sample steps. Now ECO -92, STD -105, HQ -146; gain
reduction on programme within 0.14 dB of before; CPU unchanged.
