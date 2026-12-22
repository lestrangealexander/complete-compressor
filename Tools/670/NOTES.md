# The 670 — sources, derivations, measurements

## Sources
- Fairchild Model 670 instruction manual, Dec 1959 (archive.org JL10882): specifications, the INPUT vs OUTPUT
  curves (p. 13), the IM distortion vs limiting graph (p. 8), threshold and balance procedures, schematic A-96039
  (p. 16).
- Redrawn schematic (archive.org JL10881), read against A-96039 (R101 / R102 are 180 ohm on the original).
- C. Raffensperger, "Toward a wave digital filter model of the Fairchild 670 limiter", DAFx-12: the balance network
  as 705 ohm to -3.1 V, the grid bias -7.2 V, the time-constant table, a black-box sidechain (12AX7 pair as a smooth
  dead zone, gain 8.4, clip 100 V, germanium bridge, 160 ohm output resistance, 0.5 A).
- JJ 6386 LGP datasheet (transfer curves Ia(Ug) at Ua 100-300 V, digitised in
  `Tools/670/tubefit.py`) — "twin triode with exponential transfer characteristics".
- groupDIY: the output transformer is a Triad HS-52, 20k : 600 (wired out of phase), 80 % nickel core; the
  sidechain input transformer is a UTC Y-6431, 1 : 9.6.

## Signal amplifier
- Four 6386 sections per side (V101A, V102A, V103B, V104B against the others), cathodes per side through R103 / R104
  680 ohm and half of R105 to the balance network, C101 4 uF between the cathode nodes.
- Solved per sample (2x2 Newton) for the plate-to-plate voltage and the cathodes' mean; C101 (differential cathode
  voltage) and T102's magnetising current are states. Rest: Vk 11.9 V, 5.3 mA per section (1.2 W at 230 V).
- The tube: up to six parallel triodes of different mu (the variable-pitch grid), each (s ln(1 + e^(x/s)))^ex with
  x = Vgk + Vak/mu. A four-section fit to the curves alone (rms 11 % in current) puts the cutoff too abrupt: the
  670's IM against limiting rises far faster than Fairchild's graph past 12 dB. Fitted jointly to the curves and the
  IM graph (static solve of the stage, SMPTE 60 Hz + 7 kHz 4:1, the seven output levels): five sections, mu 4.6 to
  28.7, s 4.45 V, ex 1.47; curves rms 16 %, IM within about a factor 2 everywhere (closest at 0-12 dB of limiting and
  at no limiting against level: +16 dBm 0.4 % vs 0.5, +20 1.2 vs 1.5, +24 3.4 vs 4.0).
- T102 at 20k : 600 (ratio 5.77) into a bridging 10k load and the sidechain's 1k. Its clipping (grid current past the
  cathode, then the plates) lands at about +27 dBm, Fairchild's figure.
- T101: chosen so INPUT GAIN at 0 dB gives 10 dB of gain (unity at the -10 dB step: the manual's set-up; its
  specification says 7 dB into 600 ohm).
- Imbalance 0.4 % between the sides: a trace of 2nd harmonic and of control thump (the BALANCE trim's residue).
- Response: 40 Hz -0.4 dB, 15 kHz -0.85 dB, 20 kHz -1.8 dB (specification: 40 Hz - 15 kHz +-1 dB).

## Sidechain
- From the output, AC THRESHOLD (R115, 24k from its centre tap: the first half of the turn reaches a quarter), the
  12AX7 pair as a smooth dead zone set by the DC THRESHOLD, gain 8.4 with a 100 V swing, the germanium bridge into
  the S102 network (C109 and R137 always there).
- Fitted to the manual's curves 2-5 (in Tools/670 `scfit.py`): volts at V105's grids per output volt 8.75, the dead
  zone's softness 3.0 V, the DC THRESHOLD from 28.8 V (CCW) to 0.3 V (CW). Factory (DC 5.0, AC full) is curve 3 within
  0.7 dB: +5 in -> +3.0 (manual 3.6), +10 -> 5.0 (4.6), +15 -> 6.0 (5.3), +20 -> 6.3 (5.9), +25 -> 6.1 (6.0).
- Numerics: the bridge and network run in 2 / 3 / 4 sub-steps per sample (ECO / STD / HQ) on a parabola through the
  last three samples, the bridge's current averaged over each sub-step (first-order ADAA on its softplus), and the
  control voltage reaches the grids through a 20 kHz 2nd-order low-pass at the sub-step rate.

## Measured (Tests/engine_checks.py allfc, Tools/670/m670_probe.cpp)
- Recovery from 10 dB to within 1 dB: 0.21, 0.61, 1.76, 3.49 s (manual 0.3, 0.8, 2, 5 s). Attack (63 %): 0.18 ms
  at positions 1, 2, 6; 0.7-1.3 ms at 3-5 on a 1 kHz tone (the manual: 0.2 and 0.4 ms).
- Alias (44.1 / 48 kHz): ECO -106 / -112, STD -105 / -116, HQ -138 / -142 dB.
- CPU, one stereo instance at 48 kHz: about 20 % ECO, 23 % STD, 47 % HQ of one core.
