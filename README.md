# Guitar Tools

A VST3 plugin for guitar by Kursat, made for Ableton Live on Windows. Seven sections, in this order:

- **Compressor**: a full studio compressor: 16 styles (clean and exact, punchy, smooth, upward, multiband, tube, optical and vintage kinds, plus Expander for hum and noise between notes, and Pedal, like a guitar compressor pedal), Threshold, Ratio up to infinity, Knee, Range, Attack, Release, Auto release, Hold, Lookahead, an **Upward** stage with every style (lifts quiet notes), **Auto gain** Off / Static / Dynamic with a Gain control on top, Character (Tube, Diode, Bright, Tape), Mix up to 200 %, Dry level (parallel compression), Delta, oversampling up to 32x, a side chain (6-band EQ, an external input, tempo pulses or MIDI notes, stereo link, Mid/Side modes, Audition), a level history, the curve with a live dot, meters with loudness (LUFS, true peak), and **Learn** (play for 10 s; it sets Threshold and Gain).
- **Envelope filter**: a filter that moves with your playing (envelope filter, auto wah), with a wave (LFO, also synced to the tempo) or with a pedal (link it to an expression pedal with MIDI Learn: a wah pedal). Wah, low pass, band pass, high pass, peak and notch, 12 or 24 dB, Resonance, Drive, From/To range, Sensitivity, Attack, Release, Up or Down, stereo LFO, Mix, and a live picture of the filter.
- **Transpose (beta)**: shifts the guitar up or down in pitch, so you can play in a lower tuning without retuning. Made for 6- and 7-string guitar. Live: 2 ms of delay for down-shifts, 7 ms up. **Tone match** puts back the pickup's tone peak that a shift moves (press Learn and play for 20 s). For recorded tracks, the **Studio render** tab transposes a DI file with the best quality (not real time) and you drag the result back into Ableton.
- **Doubler**: turns one take into a real-sounding double (or quad) track. It is not a widener or a delayed copy. Every take plays each note a little early or late, a little sharp or flat, louder or softer and brighter or darker, like a player recording the part again. The original is take 1 and moves too, so no take is always first.
- **Tremolo**: Standard, Optical, Bias, **Harmonic** (the lows and highs take turns, with its own Crossover, Split and Balance) and Pan. Six wave shapes with Smooth and Symmetry, Rate or tempo Sync, Depth, stereo phase, Restart on pick, Rise, and Dynamics to depth and rate (your playing controls it).
- **Delay**: a full studio delay: Single, Dual, Ping-Pong and Rhythm modes, tempo sync, tape or fade time changes, feedback up to 100 %, cross feedback, groove, feel, accent, 16 taps with patterns, 33 echo styles with a style editor (saturation, wobble, flutter, diffusion, tone EQ, noise), six filters in the loop, an 8-band EQ on the echoes only, 2x/4x/8x oversampled saturation, lo-fi, dynamics, pitch, reverse, freeze, ducking, trails, section presets, and modulation (4 XLFOs, 2 envelopes, 2 followers, 2 MIDI sources, 6 XY pads, 24 slots). A switch puts it before or after the Reverb.
- **Reverb**: a full studio reverb: six styles (Modern, Vintage, Plate, and extra Chamber, Spring and Shimmer), Space, Decay Rate, Predelay, Character, Thickness, Distance, Brightness, Width, a 6-band Decay Rate EQ, an 8-band EQ on the reverb sound only, Ducking, Auto Gate, Freeze, and IR import (drop an impulse response on the window).

The **[manual](docs/MANUAL.md)** explains every section and control, with tips on what to use when.

Presets, Undo/Redo, A/B, MIDI Learn, Bypass and the window Size (drag the corner, or fit to the screen) are in the header and cover all sections. A section that is switched off uses no CPU and adds no delay; when the plugin is bypassed it adds none at all.

## Install

Download the setup .exe from [Releases](https://github.com/kuzunlu/guitar-transpose/releases), run it, then rescan plugins in Ableton. It shows up under **Kursat**.

## Use the doubler

1. Put Guitar Tools on a **stereo** track, after your amp sim.
2. Switch on **Doubler** (the power button). Takes = 2 (double) is the main feature; 4 (quad) is beta.
3. Press **New takes** until you like it. Hover over any control for help.
4. For recorded tracks, set **Mode** to **Studio** (it changes only the Doubler): it listens ahead (about 0.7 s, Ableton
   makes up for it), finds every pick, lets takes come early as well as late, and gives the copies new overtone detail.

The window shows a **Stage** (one speaker per take, how late it plays and its pitch), the **Takes** (the last 3 seconds of every take; each pick is blue when that take came early, orange when late) and a **Mono** strip (does it hold up when summed to mono).

## Where the project stands

- The sound engines are first built and tested in Python + NumPy, in `reference/`. These files are the spec for the C++ code in `core/`.
- The doubler is in C++ (`core/src/DoublerEngine.cpp`, Studio parts in `core/src/DoublerStudio.cpp`).
- The compressor is in C++ (`core/src/CompressorEngine.cpp`, loudness in `core/src/LoudnessMeter.cpp`). Every behaviour is a formula, and its tests check them one by one (PLAN 19).
- The reverb is in C++ only (`core/src/ReverbEngine.cpp`): a feedback network is too slow to tune in Python. Its tests measure the decay per octave.
- Transpose is in C++: the Live engine (`core/src/LiveEngine.cpp`, predicted partials + varispeed), the Studio
  render engine (`core/src/OfflineEngine.cpp`) and Tone match (`core/src/ToneMatch.cpp`). `tools/render` and
  `tools/eval/compare.py` score them against the Python reference.

The full plan is in [PLAN.md](PLAN.md). Decisions are in [docs/DECISIONS.md](docs/DECISIONS.md), measured numbers in [docs/RESULTS.md](docs/RESULTS.md).

## Build (Windows)

Needs Visual Studio Build Tools 2026 with the C++ workload (it includes CMake and Ninja).
JUCE, Signalsmith and Catch2 are downloaded by CMake at pinned versions (see [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md)).

```
scripts\build.bat Release
scripts\test.bat Release
```

The plugin ends up in `build\Release\plugin\TransposePlugin_artefacts\Release\VST3\Guitar Tools.vst3`.

A release is made on this PC, not with GitHub Actions: tag the commit, then run
`powershell -ExecutionPolicy Bypass -File scripts\make-release.ps1` (add `-Publish` to upload it with `gh`).
It needs Inno Setup 6.

## Python reference

Needs Python 3.14 and NumPy.

```
cd reference
python run_tests.py all
python render.py in.wav out.wav -2
```

## License

All rights reserved. You may read the code, but not copy or reuse it.
JUCE is used under its free Starter licence. Third-party notices: [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
