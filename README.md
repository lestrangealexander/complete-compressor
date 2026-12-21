# Complete Compressor

Sound Aquarium Recording. Five circuit-modelled hardware compressors in one plugin, in two chainable
slots: 1176 (Blackface LN), LA2A, LA3A, 670 and TG (the Chandler TG12413 Zener Limiter). Every model
follows its real circuit stage by stage, is oversampled with linear-phase filters at a constant latency,
and is tuned to measurements of the hardware.

**Status: phase 1.** The plugin shell and the LA2A are built. The 1176, LA3A, 670 and TG are greyed
out on the faceplate until their phases arrive (next is the 1176). The LA2A is fitted to recordings of
a real Teletronix LA-2A (the SignalTrain data set, below); its vintage voice is the default and the
reissue voice is in the advanced panel.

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
  across the recorded PEAK REDUCTION settings in both modes).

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

| Control | What it does |
|---|---|
| SLOT A / SLOT B | the two slots: A runs first, then B. Each keeps its own settings; B can be OFF |
| MODEL | the unit in the slot shown. Changing it crossfades, so it never clicks |
| PEAK REDUCTION, GAIN, MODE | the LA2A's own controls, as on the hardware |
| GR / IN / OUT | what the meter shows: gain reduction, input or output VU |
| ADV | calibration (0 VU = −18 dBFS by default), render quality, auto gain's held value with RELEARN, and the LA2A's voice (vintage or reissue) and HF emphasis (the rear R37 trim). The arrow resets this panel |
| SC HPF | high-pass filter on the detector, 20 to 500 Hz, or OFF |
| STEREO | LINK: one detector for both channels. DUAL: independent channels. M/S: mid and side. When not linked, the panel header picks which channel's controls are shown, and the meter's second needle shows the other channel |
| EXT KEY | the detector listens to the host's sidechain input (faint when the host sends none) |
| MIX | parallel compression; 0 % is a bit-exact copy of the input |
| AG | auto gain: learns over a few seconds of playback how much level the processing takes away, then holds it. It keeps its value with the session and with presets. With AG on, GAIN no longer changes the level (its arc turns yellow): it sets how hard the tube amplifier is driven |
| OUTPUT | trim after everything, −12 to +12 dB |
| DELTA | plays only what the processing changes |
| BYPASS | latency-matched, click-free bypass |
| OS | playback quality: ECO, STD (default) or HQ. Offline renders use the render quality in ADV (HQ by default) |
| MENU | presets, interface size; the version is shown at the top |

Double-click a control to type a value; Alt/Option-click returns it to its default. The latency is
the same for every model, slot and quality, so switching never moves the timing.

## Building

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target CompleteCompressor_VST3      # also CompleteCompressor_AU on a Mac
```

CMake fetches JUCE 9.0.6 (or use `-DCC_JUCE_PATH=...`). `-DCC_BUILD_TOOLS=ON` adds `CCSnapshot`, which
renders the editor to PNG and drives its controls. The engine has no JUCE dependency:
`Tests/cc_render.cpp` renders WAV files through it (`--cpu` measures it, `--rtcheck` confirms nothing is
allocated on the audio thread while every setting is switched) and `Tests/engine_checks.py all` checks
latency, the bit-exact MIX 0 % and bypass, aliasing, distortion, clicks and auto gain. `Tools/fit/fit_la2a.py` fits the LA2A to the
SignalTrain recordings.

## Credits

- LA-2A reference recordings: the SignalTrain LA2A data set by Hawley, Colburn and Mimilakis
  (Zenodo, record 3824876), CC BY 4.0.
- DM Sans (SIL Open Font License, `Resources/DMSans-OFL.txt`) and Yellowtail (Apache License 2.0,
  `Resources/Yellowtail-LICENSE.txt`).
- Built with JUCE.
