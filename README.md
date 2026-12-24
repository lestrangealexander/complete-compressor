# Complete Compressor

Sound Aquarium Recording. Six circuit-modelled hardware compressors and one transparent digital compressor
in one plugin, in two chainable slots: 1176 (Blackface LN), LA2A, LA3A, 670 (Fairchild), TG (the Chandler
TG12413 Zener Limiter), 33609 (Neve, the original "metal knob" unit) and CLEAN. Every hardware model follows
its real circuit stage by stage, is oversampled with linear-phase filters at a constant latency, and is
tuned to measurements and published figures of the hardware.

**Status: v1.3.3, test build.** All six units and CLEAN are built, on the new faceplate (below). The LA2A is
fitted to recordings of a real Teletronix LA-2A (the SignalTrain data set, below); its vintage voice is the
default and the reissue voice is on the faceplate. The 1176 is derived from UREI's Rev D schematic, checked
stage by stage against a circuit simulation and tuned to published measurements of a vintage Blackface. The
670 and the 33609 are calibrated to Fairchild's and Neve's own published curves and specifications (below).

**Aliasing (v1.3.3).** The checks now hold 32 tones, 16 per rate log-spaced from 1 to 19.5 kHz at 44.1 and
48 kHz, each 3 s and read over its last second (the slow units settle first); until v1.3.2 they used 5, 10 and
15 kHz read from 0.5 s, which missed worse cases between and above them. The bars (ECO −85, STD −100, HQ −120 dB)
hold for tones up to 18 kHz; above that music has little energy, and those tones are measured and reported. What
the sweep found, and what changed:
- The LA2A's and the LA3A's opto cell switches between its attack and release with the light's ripple. Stepped at
  the control rate (12 to 48 kHz), that switching folded the ripple's harmonics down to a few tens of Hz (−75 dB
  at STD, sidebands 24 Hz from a 1 kHz tone). The cell now runs every sample, blends attack and release over 2 %
  of its level instead of switching, and the divider takes its conductance averaged over each control step; the
  panel's (and the lamp's) drive is read over two half-sample steps. The LA2A tracks the SignalTrain recordings of
  a real LA-2A a little better than before (0.951 dB rms against 0.961). No more CPU.
- The 33609's limiter detector switches hard near the peaks, where a straight line between sub-steps misplaced
  the moment it crossed its threshold (−84 dB at STD on some tones, at ordinary settings). While it conducts it
  is now read over four pieces of each sub-step. Neve's figures are unchanged; no measurable CPU.
- Left as they are, by the owner's choice (their bars hold to 15 kHz): the 1176 at ECO (−75 dB on a hot 16 kHz
  tone at 44.1 kHz; running ECO like STD fixes it for about 25 % more CPU at ECO) and at HQ (−117), and the 670 at
  STD (−98 on some tones above 15 kHz). In both the main circuit's very high harmonics fold back; only a higher
  internal rate (about twice the CPU) fixes them.

Since v1.2 the 1176 and the LA2A reach heavy compression as the hardware does: with the 1176's INPUT fully
up, 4:1 starts compressing (1 dB) at −32 dBu, UREI's figure (it was −10); the LA2A's PEAK REDUCTION fully
up starts at about −30 dBu, as the Teletronix manual says (it was −18). The LA3A already matched UREI's
figures. The sound of each unit is unchanged, only where the knobs sit for a given amount of compression.

### What CLEAN does (v1.3)

A compressor with no hardware behind it, built to change the level and nothing else. All a compressor's
distortion comes from its moving gain, so everything here keeps that movement smooth:

- **Detector**: feed-forward, in dBFS on the oversampled signal. PEAK reads the true peak between samples
  (a parabola through each peak and its neighbours), so a steady tone's reading doesn't wobble as its peaks
  drift across the sample grid. RMS averages over 10 ms and reads a sine at its peak, so THRESHOLD means the
  same in both. EXT KEY and HPF work as on the other models.
- **Curve**: THRESHOLD −60 to 0 dBFS, RATIO 1:1 to 20:1 then ∞:1 at the end of the turn, KNEE 0 (hard) to
  12 dB wide.
- **A fixed 5 ms look-ahead (v1.3.1)**: the reduction a peak needs ramps down smoothly over the 5 ms before it
  and is complete as the peak arrives, so at the fastest ATTACK nothing gets through and the gain still moves
  some 50 times more slowly than a 0.1 ms attack would. In a prototype of the same gain control this left
  no measurable distortion on hard transients (the test tone's own −103 dB, against −44 dB for a plain
  0.1 ms attack). Every model's delay is 5 ms longer for it, in both slots, so the plug-in's latency is the
  same whatever is loaded: 888 samples at 44.1 kHz, 926 at 48 kHz.
- **Timing**: ATTACK 0.1 to 100 ms (slower settings let transients through, as a compressor's attack does;
  with 10 ms, the default, a snare's first few ms pass about 10 dB above the rest, with 1 ms about 2 dB),
  RELEASE 10 ms to 2 s. The reduction is held for a quarter of RELEASE (20 ms at most) before it lets go,
  so low notes don't ripple.
- **INPUT** ±12 dB into the compressor.
- **Auto gain (v1.3.1)**: with AG on, CLEAN makes up its own reduction by the loudness its curve takes off the
  material it is getting: a
  running histogram of the detector's level through the gain's own hold, attack and release over the last
  2 s, each level weighted by the signal's power, evaluated at the current THRESHOLD, RATIO, KNEE and INPUT.
  Auto gain then learns only the rest (about 1.3 dB). Moving THRESHOLD or
  INPUT by 30 dB either way leaves the level within about 1 dB of where it settles, on loud, quieter and
  quiet material alike, and never more than 3.3 dB over it. (v1.3.0 read the curve at a 0 VU sine whatever
  the material, so quieter material got louder as THRESHOLD went down.)

Measured: the static curve within 0.01 dB of the formula at every ratio and knee; THD below −150 dB on a
steady tone from 50 Hz up, 10 dB into compression (4:1); with a 10 ms release a 50 Hz tone does distort, as
any compressor that fast must. Frequency response flat to 0.01 dB, 20 Hz to 20 kHz. Aliasing at the worst fast settings: ECO −146, STD −152,
HQ −144 dB at 44.1 kHz; −147, −149, −149 dB at 48 kHz. CPU at 48 kHz: 5.2 % (ECO), 7.8 % (STD), 11 % (HQ) of
one core. Auto gain matches within 0.2 dB on 13 of the 16 test settings, up to 21 dB of brickwall limiting;
with 25–37 dB of ∞:1 limiting and a slow attack it is 0.4–4.7 dB off.

### What the 670 models (v1.0)

The Fairchild 670 from Fairchild's 1959 manual and schematic (A-96039), Raffensperger's DAFx-12 paper on it,
the JJ 6386's published curves, and the transformers' known types. Everything in the signal path except phase:

- **The push-pull variable-mu stage, solved as a circuit**: INPUT GAIN (the 600 ohm bridged-T, 1 dB steps)
  into T101, eight 6386 sections in push-pull (four per side) biased at -7.2 V through T101's centre tap, which
  also carries the control voltage; each side's cathodes through 680 ohm and the balance network, C101 (4 uF)
  between them; T102 (a Triad HS-52, 20k : 600) into a bridging load. The plate-to-plate voltage and the cathodes
  are solved together every sample, so the gain, the distortion and how they change with the control voltage all
  come from the tubes themselves. The 6386 is a remote-cutoff ("exponential") triode, modelled as parallel
  triodes of different amplification factor, fitted to its plate curves *and* to Fairchild's graph of IM
  distortion against limiting at seven output levels: mostly odd harmonics, rising steeply past about 12 dB of
  limiting, as Fairchild drew. A 0.4 % difference between the sides leaves a trace of 2nd harmonic and of control
  thump. Grid current near clipping (about +27 dBm out, Fairchild's figure); transformer saturation and hysteresis.
- **The sidechain as Fairchild built it**: fed from the output (a feedback limiter), THRESHOLD (R115, with R113's
  tap: the first half of the turn covers a quarter of the range), the 12AX7 pair biased past cutoff by the DC
  THRESHOLD (at its factory setting), the 12BH7 and 6973 driver into T104, the germanium bridge, and
  the TIME CONSTANT network with every value (positions 5 and 6 charge a second, slower path only when limiting
  goes on). Fitted to the manual's INPUT vs OUTPUT curves 2 to 5; the factory setting lands within 0.7 dB of
  curve 3.
- Recovery from 10 dB to within 1 dB: 0.2, 0.6, 1.8 and 3.5 s at positions 1 to 4 (Fairchild: 0.3, 0.8, 2, 5).
  Response 40 Hz -0.4 dB, 15 kHz -0.85 dB (Fairchild: 40 Hz to 15 kHz ±1 dB). Unity gain at INPUT -10 dB.
  M/S reads LAT / VERT, as on the unit. Tools/670/NOTES.md lists every source, fit and measurement.

### What the 33609 models (v1.0)

The original Neve 33609 ("metal knob": discrete BA440 amplifiers, Marinair / St Ives transformers). Its gain
cell and sidechains are from Neve's circuit diagram EX11475 (the later board, which carries the same circuit)
and the 33609/J technical handbook; the controls from the unit. Everything in the signal path except phase:

- **The diode bridge as a circuit**: the input transformer, the balanced pad (R48 / R49 47k into R11 5k6, about
  25 dB down) and the four-diode bridge across R11, solved every sample: the control current biases the
  diodes, whose resistance across the signal falls as it rises. The bridge bends the signal like a long-tailed
  pair (mostly odd order, softly), more the harder it works; D14 and D15 differ slightly (a trace of even order
  and of control thump). Then the followers, the bridge-driver transformer, the BA440 to its rails with GAIN
  MAKE-UP (only while the compressor is in), and the output transformer with saturation and hysteresis.
- **Both sidechains**: the compressor after the bridge and before the make-up (TR5 on one half-cycle, the ratio
  network's logarithmic law and soft knee, C13 through R31), the limiter after the amplifier (both
  half-cycles, the threshold detector, C14 through R28, and R30 alongside on FAST). The larger of the two drives
  the bridge; LINK ties the two channels' control voltages, as RL3 does. A1 and A2 recover fast from short
  peaks and slowly from sustained reduction (a second capacitor that only charges when the reduction lasts).
- Calibrated to Neve's own tests: the five ratios give 6.9, 5.5, 4.0, 3.0 and 1.9 dB more output for 10 dB more
  input (Neve: 6.5, 5, 3.5, 2.5, 1.5 with their tolerances); the limiter holds +10 to +20 dBu in within 0.1 dB at
  its +8 setting; attack 2.2 ms FAST and 4.2 ms slow (Neve: 2 and 4 ms ±1); distortion 0.001 % with both sections
  out at +9 dBu, 0.07 % compressing 6:1 with full make-up, 0.43 % limiting a +22 dBu input (Neve's maxima:
  0.075, 0.2 and 0.45 %); flat within 0.05 dB 20 Hz to 20 kHz. Tools/33609/NOTES.md has the sources.
- **The limiter's THRESHOLD goes lower than the unit's (v1.3.2)**, down to −14 dBu instead of +4. On the unit it
  sits 24 dB above the compressor's lowest and listens after the compressor and GAIN, so behind a compressor
  working hard it hardly limits at all. From +4 up it is the unit, bit for bit; below +4 it is the same
  circuit with the threshold detector's reference lowered. On programme the limiter alone takes about 20 dB at
  −14 (6 dB at +4), and it now adds reduction behind a compressor at −20 dBu 6:1. It stops at −14 because
  from −16 the circuit's own loop overshoots and hunts on the 800 ms and A1 / A2 recoveries: on a quiet signal
  the bridge takes more reduction per control volt than the detector's drive was built for. Auto gain can make
  up as much as 34 dB of reduction (it stopped at 24 before v1.3.2), which the limiter down there with GAIN up
  can take.

Left out on both: noise and hum, and phase. Each unit is one channel per side of the plugin, as the hardware is.

### What the TG models (v0.5)

Chandler's TG12413 Zener Limiter is EMI's zener limiter with new controls around it, and Chandler doesn't
publish its circuit. The model is EMI's own TG12413 board, from its circuit diagram (TG12413 D101, with every
value) and EMI's description of it, with Chandler's controls on it. Everything in the signal path except phase:

- **The gain cell as drawn**: EMI's L pad (R78, R79, with C24 and R80 lifting the top slightly), VT1, then the
  VT5 / VT6 long-tailed pair with 3k9 in each emitter and two HS2051 zeners (5.1 V, matched pairs) in each
  collector, the tail being the control current. A zener's voltage goes as the log of its current, so its
  impedance and the cell's gain go inversely as the current. A big signal expands on the zener side while the
  pair's junctions compress it a little on the input side: a sine "triangulates", as Chandler puts it, rather
  than clipping. The pairs are matched to within a fraction of a percent: a trace of even order.
- **VT8 / VT10** (+7 dB, rejecting the control's push-push), OUTPUT (EMI's S3: ±10 dB in 1 dB steps) and the
  virtual-earth line amplifier (+14 dB, its class-A swing); transformers with core saturation and hysteresis.
- **The detector as built** (after the cell: a feedback limiter): VT2 / VT3 (+9 dB), C2 / C6, VT13 / VT14
  whose collectors must swing past a back-off before VT15 conducts (computed from the drawing: about 7.5 V in
  LIMIT, 3 V in COMPRESS), the VT16 / VT17 virtual-earth amplifier (3 dB; in LIMIT R39 and three diodes take it
  to about 20 dB, rounding the knee), D11 into C18 through the attack resistor, discharged through the release
  resistor. Then VT24: 0.21 mA of control current per control volt, 1.2 mA per volt in the 8 dB overload
  region (VT27), until VT24 saturates. COMPRESS comes out 2:1 from the circuit itself (the control voltage
  follows the output, the gain falls as the current rises), steeper near its knee, and limits in the
  overload region, as EMI says it does.
- **Chandler's controls**: INPUT (21 steps; the dial's 1 to 11 on every other one), OUTPUT, ATTACK (11
  positions, 2 is EMI's) and RELEASE (21, EMI's six among them) with Chandler's times for COMP 1, COMP 2 and
  LIMIT, the THD toggle (the limiter disengaged, the signal still through the cell and every amplifier), and
  the input gain toggle (LOW or HIGH, 6 dB more). Chandler's own sidechain filter is left to HPF. The THD
  switch is labelled DRIVE ONLY on the faceplate.

Tuned to EMI's and Chandler's figures: THD mode 2 % at 0 dBu with INPUT full (and 0.045 % at the dial's 7,
where Chandler marks .04 %); while limiting, 0.14–0.21 % up to 20 dB (EMI: normally under 0.2 %) and 0.5 % in
the overload margin (EMI: about 0.5 %); LIMIT holds the output within 2 dB over 27 dB of limiting; flat to
−0.1 dB at 20 kHz. Tools/tg/NOTES.md lists every source and derivation.

Left out: noise and hum; Chandler's sidechain filter (HPF does that job). Open: at +4 to +5 dB in THD mode
the model gives 6–7 % (Chandler: "around 5 %").

### What the LA3A models (v0.4)

The UREI LA-3A from its schematic (C/1186 rev E) and UREI's manual, everything in the signal path except phase:

- **The optical attenuator as drawn**: the input transformer's high-impedance winding (loaded by R2) into
  R1 68k with C15 across it, the T4B's photocell, and the GAIN and PEAK REDUCTION pots both loading it.
  COMPRESS/LIMIT keeps or shorts R3 between the two pots' nodes, so in LIMIT the detector also hears some of
  the uncompressed signal. C15 lifts the top a little more as the cell is lit.
- **The T4B**: the same cell as the LA2A's (UREI used one part in both), with the LA2A's fitted physics.
- **The detector as built**: PEAK REDUCTION into C6 and Q7 (its own high-pass in the tens of Hz), the rear
  HF contour in Q7's emitter (R28, R29, C7), the lamp driver with C13's low-frequency shelf, the step-up to
  the panel and the driver's swing. The driver lights the panel harder than the LA2A's 6AQ5, so a big peak is
  caught in about a millisecond while small ones take a few: the LA3A's attack.
- **The solid-state amplifier**: heavy feedback, so clean until its output stage meets the +27 V rail
  (+27 dBm on peaks, a little sooner below the half-supply point than above); transformers with core
  saturation and hysteresis.
- **The rear GAIN switch** (30 or 50 dB: the input pad), on the faceplate, and the **HF contour** (flat, its
  factory setting; no longer on the faceplate).

Tuned to UREI's figures: 50 dB of gain (30 with the pad), +27 dBm peaks, 0.03 % THD at +24 dBm (UREI: under
0.35 %), flat to −0.3 dB at 20 kHz; the static curves of UREI's own GR plot for COMPRESS and LIMIT within
0.32 dB rms; half the reduction back in about 45 ms, the rest over seconds; the HF contour about 7–10 dB
more reduction at 15 kHz fully up. Tools/la3a/NOTES.md lists every source and choice.

Left out: noise and hum. Open: a steady 50 Hz tone at 15 dB of reduction distorts more in the model
(about 3 %, as the LA2A's cell does) than Teletronix's figure for programme (0.7 %).

### What the 1176 models (v1.1)

The Blackface 1176LN (Rev D/E), everything in the signal path except phase:

- **The FET gain cell, solved every sample**: R5 against the 2N5457, with the LN circuit's source
  bootstrap (the source carries half the signal) and the gate's share of the signal from the R86 tap,
  so its even-order distortion nulls as on a calibrated unit. A real JFET's gradual pinch-off is included,
  set by the measured unit's third harmonic.
- **The control circuit as built**: the ratio board's AC and bias ladders, the Q7-Q10 sidechain amplifier
  with its antiphase outputs and their swing limits, the coupling capacitors, the FDH333 rectifier (with the
  small DC offset between its halves that leaky capacitors and diode spread give a real unit), ATTACK
  (R54 + 25k pot) into C22, RELEASE (5M pot + R57) back to the Q-bias wiper. The gate takes half of C22 at
  once and the other half through C9 over about a second, which gives the 1176's programme dependence:
  sustained compression deepens for about a second, and recovery has a fast half and a slow tail of a few
  seconds. Ratios come out of the circuit (about 4.8, 8.5, 13.6 and 24 above threshold, as measured units
  show), as do the thresholds that move with the ratio.
- **All buttons**: the switch shorts both ladders and pulls the bias about 1.2 V more negative, so the FET
  rests beyond pinch-off: a dead zone, then late, hard, overshooting compression with lots of distortion
  (about 16 % SMPTE IMD; the measured unit gave 18.5 %, with its meter out of calibration in this mode). The GR needle pins to the right at rest, as on the units.
- **ATTACK fully left clicks into OFF**: no gain reduction, just the amplifiers.
- **Preamp and class A line amplifier**: 26 dB preamp; the line amp's clipping (+26.5 dBu) and its
  transformer feedback; 45 dB through the unit with both knobs up, as specified.
- **Transformers**: core saturation and hysteresis on input and output.
- **Internal trims**: the R86 distortion trim at NULL (the factory setting) and the Q-bias at UA's 1 dB of
  loss at rest. They are no longer on the faceplate; a host can still automate them.
- **Gain staging (v1.2)**: UA's 45 dB through the unit is split so that, with INPUT fully up, 4:1 starts
  compressing at UREI's −32 dBm (8:1, 12:1, 20:1 at −30.4, −29.5, −28.1 dBu, where UREI give −27, −26, −25:
  the circuit's ratios sit closer together than UREI's, an open item). With INPUT high and ATTACK at OFF the
  amplifiers now distort as a driven unit does (2 % at +16 dBu in with INPUT 30 and OUTPUT 18).

Checked against the measured Blackface (Austin Moore's thesis, about 7 dB of reduction): SMPTE IMD
2.0-2.7 % at 4:1 (measured 2.1-2.5 %), 2.2 % at 20:1 (2.9 %), 0.42 % at release 5 (0.52 %); THD at 1 kHz
while limiting 0.21 % with H2 -57 and H3 -58 dB (0.16 %, -58 and -58), 2.6 % at 50 Hz (2.5 %), and 0.07 %
at 1 kHz and 0.08 % at 50 Hz between hits (0.05 and 0.12 %). Against UA's UADx 1176LN Rev E in Plugin
Doctor: 63 % recovery in 0.13, 0.90 and 1.41 s at RELEASE 7, 4 and 1 (UADx 0.10, 0.71, 1.20) and ATTACK 3's
onset within about 0.2 ms. The release is quicker than the idealised circuit simulation's, whose FET pinches
off sharply: half a second after a hit 1.7 dB is still held, against its 4.0. Each ratio's static curve
stays within 0.2 dB of v1.0's, which followed the circuit within 0.4 dB. Tools/1176/NOTES.md has every
figure.

Left out: the frequency response is flat (UA specify ±1 dB 20 Hz-20 kHz; the output transformer's
data aren't published, so its low-frequency behaviour would be a guess); noise and hum.
Open: the thresholds sit closer together than UADx's and UREI's (20:1 about 2.5 to 3 dB lower relative to
4:1); the circuit's own spacing is kept.

### What the LA2A models (v0.2)

Everything in the signal path except phase (the plugin stays phase-linear, so it nulls and sums cleanly):

- **The amplifier, solved from its circuit**: two 12AX7 stages and a 12BH7 cathode follower with the
  overall feedback loop, solved for every input level (Koren tube models). Its distortion (0.22 % at
  +10 dBu out on the reissue, 0.38 % on the vintage voice, mostly 2nd harmonic) and its clipping come
  from the circuit, not from a curve drawn to match.
- **Grid current and bias shift**: when the second stage is driven into grid current, its coupling
  capacitor charges and moves the bias, then recovers over about 50 ms (the "blocking" after a hard hit).
- **Power-supply sag**: the amplifier and the 6AQ5 panel driver draw more current on loud passages, the
  supply dips through its filter, and the amplifier's headroom follows (bloom).
- **Transformers**: core saturation and hysteresis on the input and output transformers (more low-frequency
  distortion on loud bass, as on the hardware; the vintage voice has older, softer iron), and the output
  transformer's top-end lift measured from the SignalTrain recordings (+0.3 dB at 10 kHz, +0.6 dB at
  15 kHz, +0.7 dB at 18 kHz), magnitude only.
- **The T4 cell and electroluminescent panel**: fitted to the recordings (about 1 dB rms level error
  across the recorded PEAK REDUCTION settings in both modes). Since v1.2 the sidechain has 12.1 dB more
  gain, so PEAK REDUCTION fully up starts compressing at about −30 dBu (the Teletronix manual's figure).
- **HF emphasis**: the rear R37 trim stays at its factory setting (it is no longer on the faceplate).

Left out: the transformers' low-frequency roll-off (about −0.4 dB at 20 Hz on the hardware), because it
can't be had without its phase shift; noise and hum.

The Mac build is AU and VST3, universal for Apple Silicon and Intel, and needs macOS 11 or later.
The Windows build is a 64-bit VST3 for Windows 10 or 11. Builds are for personal use, so they are
not notarised or code-signed. There is no AAX build: in Pro Tools, use your VST3/AU wrapper (it passes
the sidechain through for EXT KEY).

## Installing on a Mac

1. Download `CompleteCompressor-v<version>-mac.zip` from the latest build on the repository's
   **Releases** page and double-click it to unzip it.
2. Copy the plugin files:
   - `Complete Compressor.component` goes in `~/Library/Audio/Plug-Ins/Components/`.
   - `Complete Compressor.vst3` goes in `~/Library/Audio/Plug-Ins/VST3/`.

   In Finder, use **Go › Go to Folder…** and paste the path. `~` is your home folder.
3. The plugins aren't notarised, so clear the download quarantine once. Paste this into Terminal:

   ```
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"Complete Compressor.component" ~/Library/Audio/Plug-Ins/VST3/"Complete Compressor.vst3"
   ```

4. Restart your DAW and rescan plugins. In Logic, AU plugins are validated automatically at launch.

When you update to a newer build, quit the DAW, replace both files, run the same `xattr` line again
and restart the DAW.

## Installing on Windows

1. Download `CompleteCompressor-v<version>-win64.zip`. Before unzipping, right-click it, choose
   **Properties**, tick **Unblock** if it's shown, then click **OK**.
2. Unzip it and copy the whole `Complete Compressor.vst3` folder into `C:\Program Files\Common Files\VST3\`.
   Windows will ask for administrator permission; that's normal.
3. Restart your DAW and rescan plugins.

Presets are stored in `~/Library/Audio/Presets/Sound Aquarium/Complete Compressor` (Mac) and
`%APPDATA%\Sound Aquarium\Complete Compressor\Presets` (Windows).

## The faceplate

v1.3's faceplate puts the unit's main knob, the one OUTPUT and the meter in a row of three, with the
unit's other controls below them.

| Control | What it does |
|---|---|
| BYPASS · DELTA · EXT KEY | latency-matched, click-free bypass; DELTA plays only what the processing changes; EXT KEY makes the detector listen to the host's sidechain input (faint when the host sends none) |
| STEREO on M/S | mid and side each get their own controls and detector; since v1.3.1 their auto-gain makeup is applied to mid and side before the signal goes back to left and right (v1.3.0 applied the side's to the right channel and the mid's to the left) |
| AG on DUAL or M/S | since v1.3.2 auto gain keeps the overall level the same, but not the balance between the two: it makes up both channels by one amount, the loss of the two together weighted by their level. So turning the side up or down with AG on moves it against the mid just as it does with AG off (v1.3.1 made up each channel on its own, which undid the move) |
| CH 1 / CH 2 (MID / SIDE, LAT / VERT) | in the top bar while STEREO is on DUAL or M/S: whose controls are shown. The meter's second needle shows the other channel |
| OS | playback quality: ECO, STD (default) or HQ. The 1176, the TG, the 670 and the 33609 need about twice the LA2A's processing at each setting |
| MENU · SAVE | presets; auto gain's RELEARN; the calibration (0 VU = −18 dBFS by default); the quality for offline renders (HQ by default); interface size. The version is shown at the top |
| SLOT A / SLOT B | the two slots: A runs first, then B. Each keeps its own settings; B can be OFF |
| 1176 · LA2A · LA3A · 670 · TG · 33609 · CLEAN | the unit in the slot shown (slot B also has OFF). Changing it crossfades with the level matched, so it neither clicks nor jumps. A new instance opens on the 1176 (since v1.3.2) |
| STEREO | LINK: one detector for both channels. DUAL: independent channels. M/S: mid and side (the 670 calls them LAT/V) |
| MIX | parallel compression; 0 % is a bit-exact copy of the input |
| AG | auto gain: learns over a few seconds of playback how much level the processing takes away, then holds it (hover over it to see what it holds). It keeps its value with the session and with presets. With AG on, the LA2A's, the LA3A's and the 33609's GAIN no longer change the level (their arcs turn yellow): they set how hard the amplifier is driven. After any change it holds the level at once by following the measured loss, until its new value is learned. It never makes up more than 40 dB in all, and a guard keeps the output within 12 dB of the dry signal plus its make-up |
| HPF | 12 dB/oct high-pass on what the detector hears, 20 to 500 Hz, or OFF. Every unit detects after its own gain cell, so the filter works on the signal ahead of the cell. Moving or switching it glides |
| GR / IN / OUT | what the meter shows: gain reduction, input or output VU; its reading is under it |
| OUTPUT | the plug-in's output, −12 to +12 dB, after everything. The 1176's and the TG's own OUTPUT controls are gone from the faceplate: they stay at their defaults, about unity through the unit |
| LA2A, LA3A | GAIN (the big knob), PEAK REDUCTION, MODE (COMPRESS / LIMIT); the LA2A's VOICE (VINTAGE / REISSUE) or the LA3A's REAR GAIN SWITCH (30 dB with its pad in, the default for line level, or 50 dB) |
| 1176 | INPUT (the big knob, marked in dB of attenuation, ∞ to 0), ATTACK (OFF at the end of its travel, then 1 slowest to 7 fastest) and RELEASE (1 to 7) with their nominal times, RATIO 4, 8, 12, 20 or ALL (every button in) |
| TG | INPUT (the big knob, 21 steps; it drives the limiter, there is no threshold), ATTACK and RELEASE in the chosen mode's times (a dot marks EMI's original release positions), MODE (COMP 1, COMP 2, LIMIT), DRIVE ONLY (the unit's THD switch: the limiter off, the circuit's distortion driven by INPUT) and INPUT GAIN (LOW, or HIGH for 6 dB more drive) |
| 670 | INPUT GAIN (the big knob, 1 dB steps, −10 dB is unity), THRESHOLD 0 (no limiting) to 10 (Fairchild's factory curve), TIME CONSTANT 1 to 6 with its attack and release. The DC THRESHOLD stays at FACTORY |
| 33609 | GAIN MAKE-UP (the big knob, 0 to 20 dB); COMPRESS: THRESHOLD (−20 to +10 dBu), RATIO (1.5 to 6), RECOVERY (100 ms to 1.5 s, or A1 / A2), IN; LIMIT: FAST (2 ms attack, otherwise 4 ms), LIMITER (in), THRESHOLD (−14 to +15 dBu; the unit's lowest is +4), RECOVERY (50 to 800 ms, or A1 / A2). Every control per channel and stepped as on the unit |
| CLEAN | INPUT (the big knob, ±12 dB); DYNAMICS: THRESHOLD, RATIO, ATTACK, RELEASE; SHAPE: KNEE, PEAK / RMS (above; the look-ahead is fixed at 5 ms) |

Double-click a control to type a value; Alt/Option-click returns it to its default. The latency is
the same for every model, slot and quality, so switching never moves the timing: 888 samples at 44.1 kHz,
926 at 48 kHz (each slot's oversampling filters and fixed delay, with CLEAN's 5 ms look-ahead in both).

## Building

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target CompleteCompressor_VST3      # also CompleteCompressor_AU on a Mac
```

CMake fetches JUCE 9.0.6 (or use `-DCC_JUCE_PATH=...`). `-DCC_BUILD_TOOLS=ON` adds `CCSnapshot`, which
renders the editor to PNG and drives its controls. The engine has no JUCE dependency:
`Tests/cc_render.cpp` renders WAV files through it (`--cpu` measures it, `--rtcheck` confirms nothing is
allocated on the audio thread while every setting is switched) and `Tests/engine_checks.py all` checks
latency, the bit-exact MIX 0 % and bypass, aliasing, distortion, clicks and auto gain. `Tests/knob_sweep.cpp` sweeps and
jumps any control across its whole range on programme material, AG on and off, and reports the loudest output
against the dry signal. `Tools/fit/fit_la2a.py` fits the LA2A to the
SignalTrain recordings. `Tools/1176/` holds the 1176's circuit simulation (ngspice) and the scripts that
compare the model with it (`NOTES.md` explains each stage); `engine_checks.py all76` runs the 1176's checks.

## Credits

- LA-2A reference recordings: the SignalTrain LA2A data set by Hawley, Colburn and Mimilakis
  (Zenodo, record 3824876), CC BY 4.0.
- DM Sans (SIL Open Font License, `Resources/DMSans-OFL.txt`) and Yellowtail (Apache License 2.0,
  `Resources/Yellowtail-LICENSE.txt`).
- Built with JUCE.
