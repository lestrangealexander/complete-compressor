# TG (Chandler Limited TG12413 Zener Limiter) — research notes

The plugin's TG is the Chandler Limited EMI TG12413 Zener Limiter (Wade Goeke), minus its sidechain filter
(the plugin's own SC HPF covers it). Chandler's unit follows EMI's RS168 Zener Limiter (1966/68), the
TG12345 console channel limiter (1968/69) and the TG12413 mastering console (1974).

## Sources

- Chandler Limited, *TG12413 Zener Limiter* manual (mirror: api.meleven.de, SEA distribution).
- Mix, *Field Test: Chandler Limited TG12413 Zener Limiter* (Michael Cooper).
- Tape Op review (#59).
- Still needed: the EMI circuit (RS168 / TG12345 limiter): the zener gain-control element, the sidechain,
  amplifiers and transformers. IJ Research's TG12413 clone follows the EMI schematic (GroupDIY thread).

## Controls (Chandler manual)

- INPUT: 21-position audio-taper switch (no threshold control: INPUT drives the limiter).
- Input gain/impedance toggle: HIGH = +12 dB, 300 ohm (like the RS168 prototype's "Vanderlism" setting);
  LOW = 1200 ohm, closer to the TG12345 console input, still hotter than the TG12413's unity-gain input.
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
