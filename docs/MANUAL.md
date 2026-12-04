# Guitar Tools manual

Guitar Tools is a VST3 plugin for guitar, made for Ableton Live on Windows. It has five sections. The sound goes
through them in this order:

**Compressor → Transpose → Doubler → Delay ⇄ Reverb**

(A switch on the Delay tab puts the Delay before or after the Reverb.)

![The sound goes through the Compressor, Transpose, Doubler, then Delay and Reverb in either order, then the safety limiter](images/signal-chain.svg)

Every control has a tooltip: hold the mouse over it for a short explanation. This manual explains the same things
with more room, and gives tips on what to use when.

---

## Contents

1. [Install and first steps](#1-install-and-first-steps)
2. [Things that work the same everywhere](#2-things-that-work-the-same-everywhere)
3. [The header](#3-the-header)
4. [Compressor](#4-compressor)
5. [Transpose](#5-transpose)
6. [Doubler](#6-doubler)
7. [Delay](#7-delay)
8. [Reverb](#8-reverb)
9. [Studio render](#9-studio-render)
10. [Delay (latency) and CPU](#10-delay-latency-and-cpu)
11. [Questions and problems](#11-questions-and-problems)

---

## 1. Install and first steps

1. Run the setup file from the [Releases page](https://github.com/kuzunlu/guitar-transpose/releases).
   Windows may warn that the installer is not signed: choose **More info → Run anyway**.
2. In Ableton: **Options → Preferences → Plug-ins → Rescan**. The plugin shows up under **Kursat**, as
   **Guitar Tools**.
3. Put it on your guitar track, **after your amp sim**. Use a **stereo** track: the Doubler, Delay and Reverb need
   stereo (in Ableton every audio track is stereo, so this is normal).
4. Every section starts switched off (Transpose is on, but at 0 semitones it does nothing). Switch on what you need
   with the tick box at the top of each tab.

---

## 2. Things that work the same everywhere

**On/off.** Each section has an on/off tick box. A section that is off and has faded out uses **no CPU** and adds
**no delay**. Switching on or off fades softly over 20 ms, so it never clicks.

**Changing a value.**
- Drag a slider. Hold **Shift** while you start dragging to move 10 times finer (also for the mouse wheel).
- **Ctrl+click** or **double-click** a slider: back to its default.
- Click the number box and type a value. You can type `1k` (1000 Hz), a note like `A4` or `C#3+13` (for a
  frequency), `2x` (for a level: +6 dB), or `50%` (the middle of the range).

**Section meters.** The small IN / OUT bars at the top of a tab show the level going into and coming out of that
section. The light turns red when the level went over 0 dB; click it to clear it.

**Section presets.** The **Presets** button on a tab saves or loads only that section's settings. The other
sections stay as they are.

**A preset is a snapshot.** It saves every control, the Mix and the View switches too, and loading it sets them all
back exactly.

**View.** Switches the live picture of a section on or off. Off, nothing is measured or drawn, so it uses no CPU.
A view also stops by itself while its tab is not showing.

**Trails** (Delay and Reverb). When the section is switched off or the plugin is bypassed, the echoes or the room
ring out instead of stopping. The section uses CPU until the tail is silent.

---

## 3. The header

![The header: presets, Undo and Redo, A and B, MIDI Learn, Bypass, Size and the output meter](images/header.png)

| Control | What it does |
|---|---|
| **Presets** (and **<** **>**) | Opens the preset list: search, favourites (star), tags, your own presets, a default preset for new instances, and Import IR. The arrows step through the list. |
| **Undo / Redo** | A step is made every time you let go of a control or load a preset. |
| **A / B / Copy** | Two sets of settings to compare. Copy puts the settings you hear into the other slot. |
| **MIDI Learn** | Link a knob on your MIDI controller to any control: choose Learn, touch a control, move the MIDI knob. In Ableton, send MIDI to this track (MIDI To: this track, Guitar Tools). MIDI program changes can load presets (enable them in the preset list). |
| **Bypass** | All sections fade out softly; the sound passes as it came in, with no delay. Ableton's own on/off switch does the same. |
| **Size** | The window size (75 ... 200 %), fit to the screen (Escape goes back), the output meter, and the **safety limiter** (nothing above -0.3 dB reaches your speakers; on by default). You can also drag the window's corner. |
| **Output meter** | Left and right coming out of the plugin. A red frame means the safety limiter is working. |

Presets are files in `Documents\Kursat\Guitar Tools\Presets` (you can choose another folder). The factory presets
are in its `Factory` folder and appear the first time you open the list.

---

## 4. Compressor

A compressor evens out the level. When a note is louder than the **Threshold**, it is turned down. Quiet notes pass
as they are. The result: the loud and quiet parts of your playing are closer together. That gives sustain, a steadier
level in the mix, and more "glue".

![The Compressor tab with numbered parts](images/compressor.png)

1. **The header row**: on/off, Style, Learn, Presets, View, the section meter, Max lookahead and Oversampling.
2. **The last 6 seconds** of level going in and coming out.
3. **The curve**: how each level comes out.
4. **Meters and loudness.**
5. **The small tabs**: Compression, Side chain and Output. The controls below change with them.

### Quick start

1. Tick **Compressor**.
2. Click **Learn**, choose **6 dB (medium)**, and play the part for 10 seconds the way you will play it. Learn sets
   the Threshold so your loudest notes are turned down by 6 dB, and the Gain so the level stays about the same.
3. Try a few **Styles**. For a guitar compressor pedal sound, try **Pedal**. For gentle glue, **Smooth** or **Opto**.
4. Adjust **Attack**: slow (20-50 ms) lets the pick through and sounds punchier; fast (1-5 ms) sounds smoother
   and flatter.

### The display

- **Left (2): the last 6 seconds.** Grey: the level going in. White line: the level coming out. Red from the top: how
  much the compressor turned the sound down (green: how much the Upward stage lifted it). Dashed line: the
  threshold.
- **Middle (3): the curve.** A steady level on the bottom scale comes out at the height of the curve. The thin diagonal
  line is "no change". The white dot shows where your playing is right now.
- **Right (4): meters.** IN, OUT and GR (gain reduction, how much is turned down). Below them: **loudness** in LUFS,
  the measure streaming services use. *Momentary* = the last 0.4 s, *Short-term* = the last 3 s, *Integrated* = since
  you last reset it, *True peak* = the highest peak, including the peaks between samples. **Click the loudness** to
  reset Integrated and True peak.

### The header row

| Control | What it does |
|---|---|
| **Style** | The kind of compressor (see the table below). |
| **Learn** | See Quick start. It sets Threshold and Gain once, then never changes anything by itself. With Auto gain on it leaves the Gain alone. It works with the styles that turn loud notes down (not Upward or Expander). |
| **Max lookahead** | How far ahead the Lookahead control may look: Off, 1, 2, 5, 10 or 20 ms. Any value other than Off adds that much delay while the compressor is on. |
| **Oversampling** | Off, 2x ... 32x. See [Do I need lookahead or oversampling?](#do-i-need-lookahead-or-oversampling) |

### Styles

A style is not a preset: it moves no knobs. Each style is its own way of working: how it measures the level (the
peaks, or the average over a few milliseconds), how its gain moves (the shape of the attack and release), whether it
listens before or after it turns the sound down (*feedback* styles: Tube Opto, Vari-Mu and Classic), and what its curve
looks like. Your Threshold, Ratio, Attack and the rest stay the same when you change the style, so you can compare
them easily.

| Style | What it is like | Good for |
|---|---|---|
| **Clean** | Clear and exact, very little colour. | Anything; the safe choice. |
| **Versatile** | Punchy with a slow attack, smooth with a fast one. | Rhythm guitar. |
| **Smooth** | Gentle, reacts to the average level. | Glue on a full part. |
| **Punch** | The attack and release shapes of analog gear. | Funk and picked parts. |
| **Upward** | Lifts quiet sounds instead of turning loud ones down. | Bringing up soft picking and note tails. |
| **Multiband Max** | Three bands (lows, mids, highs), each compressed on its own. | Evening out a whole part. |
| **Tube Opto** | A slow, soft optical compressor with a little tube colour. | Clean and jazz tones. |
| **Vari-Mu** | A tube compressor: the ratio grows gently with the level. | Warm, smooth leads. |
| **Classic** | A classic feedback compressor. | Rock rhythm. |
| **Opto** | Optical: lets go slowly after long, loud passages. | Sustain on leads and clean parts. |
| **Vocal** | A soft knee, reacts to the average level. | Melodic lines. |
| **Mastering** | The lowest distortion, very exact. | Gentle control. |
| **Bus** | Firm and steady. | Glue on a busy part. |
| **Pumping** | A slow start, then a fast swell back. | Rhythmic "breathing" effects. |
| **Expander** | Makes quiet parts quieter. | Hum, hiss and amp noise between notes. |
| **Pedal** | Like a guitar compressor pedal: squash and sustain. | Country, funk, clean chicken picking. |

### Compression tab

![Left: above the threshold the level is turned down, with a soft knee. Right: the Upward stage lifts sounds below the up threshold](images/compression-curve.svg)

| Control | What it does |
|---|---|
| **Threshold** | Levels above this are turned down. Lower = more of your playing is compressed. |
| **Ratio** | How much is turned down above the threshold. 4:1 = 4 dB over comes out as 1 dB over. At the top (inf) nothing gets over: a limiter. |
| **Knee** | How gently it starts. 0 = all at once at the threshold. Wider = a soft start, more natural. |
| **Range** | The most it will ever turn the sound down (or up), in dB. |
| **Auto release** | After a short peak it lets go at the Release time; after long compression it lets go slower, so it pumps less. |
| **Attack** | How fast it turns down once a note is too loud (the time to do 63 % of it). |
| **Release** | How fast it comes back up after the note gets quieter. |
| **Hold** | Waits this long after a peak before it starts to come back up. |
| **Lookahead** | Lets it see a loud note coming, so it is ready when it arrives. Only up to Max lookahead. |
| **Up thresh. / Up ratio** | The **Upward stage**, with every style: sounds quieter than the up threshold are lifted. Up ratio 1:1 = off. 2:1 = 10 dB under the up threshold comes out 5 dB under. It lifts noise too, so keep the up threshold above your noise floor. |
| **Character / Drive / Character first** | Adds colour: **Tube** (warm, even harmonics), **Diode** (harder, odd harmonics), **Bright** (like Tube, but the highs saturate first), **Tape** (soft and round). Drive = how hard. Quiet sounds stay clean. *Character first* puts the colour before the compression instead of after. |

![A loud note: Attack is how fast it turns down, Hold is how long it waits, Release is how fast it comes back up](images/attack-release.svg)

### Side chain tab

The side chain is what the compressor **listens to**. Normally that is your guitar, but it can be something else, and
you can shape it with an EQ. You never hear the side chain itself (except with Audition).

![The Side chain tab: a low cut at 120 Hz and a small lift at 2.5 kHz over the spectrum of the guitar](images/compressor-sidechain.png)

**The side-chain EQ view.** Behind the curves: the spectrum of what the compressor listens to (before the EQ).
- **Double-click** on empty space: a new band there (near the left or right edge: a low or high cut).
- **Drag a dot**: frequency and gain. Shift: finer.
- **Mouse wheel** on a dot: Q (how narrow).
- **Alt+click** a dot: bypass it.
- **Right-click** a dot: its type (bell, shelves, cuts from 6 to 96 dB/oct, notch, band pass, tilt, all pass,
  brickwall cuts), slope, placement (Stereo, Left, Right, Mid, Side) and Remove.

**Tip:** a low cut at 100-150 Hz stops the low strings and palm mutes from making the compressor pump.

| Control | What it does |
|---|---|
| **Source** | **Internal**: your guitar. **External**: the side-chain input, for example a kick drum (see below). **Tempo**: pulses on the beat, for a pumping effect. **MIDI**: MIDI notes held on this track. |
| **Tempo note / Tempo scale / Pulse length** | For Source Tempo: one pulse every note value; the scale stretches the spacing (150 % = dotted, 67 % = triplet); the pulse length is part of the spacing. The pulses follow the song position while the song plays, and keep running at the tempo while it is stopped. |
| **SC level** | Makes the side chain louder or quieter, so it gets over the threshold more or less. |
| **Stereo link** | 100 %: both sides are turned down together (the stereo image stays). 0 %: each side on its own. |
| **Channels** | Stereo, Mid (only the middle), Side (only the sides), Mid > Side (the middle decides, the sides are turned down), Side > Mid, Mid/Side (each on its own). |
| **Audition** | Plays what the compressor listens to, so you can set the EQ. Remember to switch it off. |

**Using another track as the side chain in Ableton:** set **Source** to **External**. Then on the Guitar Tools device
in Ableton, open its side-chain options (the **Sidechain** button at the top of the device) and pick the track in
**Audio From**, for example your kick drum.

### Output tab

| Control | What it does |
|---|---|
| **Gain** | Turns the compressed sound up or down (make-up gain). Works on top of Auto gain. |
| **Auto gain** | **Off**: only the Gain. **Static**: a fixed make-up worked out from the curve. **Dynamic**: measures how loud it goes in and comes out (over about 3 seconds) and makes them match; it holds still while you do not play. |
| **Mix** | Compressed sound against the original. Above 100 % the compression gets stronger. |
| **Dry level** | Adds the original sound on top: **parallel compression** (punchy and full at once). At the bottom it is off. |
| **Auto threshold** | The threshold moves with how loud you play on average, so it compresses about the same when you play softer or harder. |
| **Input / Input pan / Output / Output pan** | Levels and balance going into and coming out of the section. |
| **Delta** | Plays only what the compressor takes away, so you can hear what it does. Remember to switch it off. |

### Do I need lookahead or oversampling?

**Lookahead: usually not.** Without lookahead, the compressor only learns a note is loud when it arrives. With a
slow attack, the start of a hard pick gets through before the gain comes down (often you want that: it sounds
punchy). With lookahead, the sound is delayed a few milliseconds so the compressor is ready in time: nothing gets over
the threshold, and the attack can still be smooth. Use it only when nothing at all may get over a level (a limiter
before recording, for example). It adds delay while the compressor is on.

**Oversampling: only with Character, or with very fast times.** Fast gain changes and Character make new high
overtones. Those above what the sample rate can hold fold back down as harsh tones that do not match your notes
("aliasing"). Oversampling works at a higher rate so they have room, then removes them.
- Character off and normal times: keep it **Off**.
- Character on with Drive, or attack/release under about 1 ms: **2x-4x**.
- **16x-32x**: only for rendering a finished track; it uses a lot of CPU.
- To check by ear: play high notes and switch between Off and 4x. If you hear no difference, you do not need it.

### Factory presets

| Preset | What it does |
|---|---|
| **Gentle Glue** | Smooth style, 2:1, a soft knee, Dynamic auto gain. |
| **Country Squash** | Pedal style, 6:1, fast attack: the classic squashed clean sound. |
| **Lead Sustain** | Opto style, 4:1, plus a gentle Upward lift for long note tails. |
| **Quiet Between Notes** | Expander: hum and noise go down when you stop playing. |
| **Tempo Pump** | Pumping style with Tempo pulses on every quarter note. |

---

## 5. Transpose

Shifts the guitar up or down in pitch, so you can play in a lower tuning without retuning. Made for 6- and 7-string
guitar. (Beta.)

![The Transpose & Doubler tab: Transpose on the left, the Doubler on the right, the Doubler's view below](images/transpose-doubler.png)

| Control | What it does |
|---|---|
| **Transpose** | Semitones up or down. -2 = one whole step down (E standard to D standard). |
| **Fine** | A small extra shift in cents (100 cents = 1 semitone). |
| **Mix** | 100 % = only the shifted guitar. Lower values blend in the original. |
| **Output** | The volume after the section. |
| **Tone match / Pickup / Resonance / Learn** | A shifter moves your pickup's tone peak down with the notes, which sounds dull and woolly. Tone match puts it back. Click **Learn** and play for about 20 seconds (single notes and chords all over the neck, with the pickup you use): it sets Pickup and Resonance for your guitar once. |

It is 2 ms late for down-shifts and 7 ms for up-shifts. At 0 semitones, or switched off, it adds no delay.
For the best quality on a recorded part, use [Studio render](#9-studio-render).

---

## 6. Doubler

Turns one take into a real-sounding double (or quad) track. It is not a widener or a delayed copy: every take plays
each note a little early or late, a little sharp or flat, louder or softer and brighter or darker, like a player
recording the part again. The original is take 1 and moves too, so no take is always first.

1. Tick **Doubler**. **Takes = 2** (double) is the main feature. 4 (quad) is beta and can sound a bit phasey.
2. Click **New takes** until you like it. The same setting always sounds the same, and it is saved with the project.

| Control | What it does |
|---|---|
| **Mode** | **Live**: for playing (0.25 ms of delay). **Studio**: for recorded tracks: it listens ahead (about 0.7 s of delay, which Ableton makes up for on playback), finds every pick, lets takes come early as well as late, and gives the copies new overtone detail. |
| **Timing / Jitter / Drift** | How late a take may land (tight players 3-8 ms, loose 15-25 ms), how much that changes from note to note, and how fast the player rushes or drags over several notes. |
| **Pitch / Pitch jitter / Wander** | How far out of tune a copy may be on a note (real takes 3-10 cents), how much that changes, and slow movement inside a long note. |
| **Level / Tone** | How much louder or softer, brighter or darker a copy may play each note. |
| **Decorrelation** | Gives the copies their own fine detail, so two takes on one side do not cancel like a flanger. Keep it high for 4 takes. |
| **Width** | 100 % = takes panned hard left and right. 0 % = all in the middle. |
| **Copies level** | The copies' volume against the original. |

**The view:** the **Stage** (one speaker per take, how late it plays and its pitch), the **Takes** (the last 3 seconds
of every take; each pick is blue when that take came early, orange when late) and **Mono** (does it hold up when
summed to mono).

---

## 7. Delay

Echoes: from a single slapback to rhythmic patterns, tape and analog sounds, and modulation.

![The Delay tab: the echoes and the filters at the top, the small tabs in the middle, modulation at the bottom](images/delay.png)

**Header:** on/off, **Mode** (Single, Dual, Ping-Pong, Rhythm), **Style** (33 echo sounds: tapes, analog pedals,
digital units, choruses, radios, distortion, diffusion), **Freeze** (click to switch on, click again to let go),
**Reverse**, **Tap tempo**, **Order** (Delay then Reverb, or Reverb then Delay), the analyzer, View and Trails.

**The views:**
- **Echoes**: the input and every repeat. Drag left/right for the time, up/down for the feedback.
- **Taps** (click Taps): extra echoes inside one delay time; in Rhythm mode they are the pattern. Double-click adds a
  tap, drag moves it (Shift: off the grid), Ctrl+drag pans it, Alt+click deletes. Right-click: patterns, random,
  spacing, ramps, pan shapes, pattern files.
- **Filters**: six filters on the repeats. Drag a dot for frequency and gain; double-click empty space for a new one;
  Alt+click bypasses; the mouse wheel changes the slope or Q.

**The small tabs:**
- **Time**: time (1 ms ... 4 s) or Sync to the tempo (straight, dotted, triplet; offset 50-200 %), the second time
  for Dual and Ping-Pong, L/R offset, Feedback (up to 200 %), Cross feedback, Feedback balance, polarity, **Groove**
  (swing), **Feel** (ahead of or behind the beat), **Accent**, Prime numbers, Mid/Side, and Tape (the pitch bends
  when the time moves) or Fade time changes with Glide.
- **Taps**: pattern length and grid, the main tap, a level shape over the taps, and Warp.
- **Style**: saturation (type, in the loop or once, Drive), Noise, Oversampling (2x-8x, for clean hard drive), Low and
  High cut, Flutter, Wobble (rate, shape, spread, on the repeats or once), Diffusion (size, before or after).
- **Tone**: low, mid and high gain of the first echo, and how much each changes on every repeat (darker and darker,
  thinner and thinner...).
- **Effects**: Lo-Fi, Dynamics (compress or gate the echoes), **Ducking** (the echoes get quieter while you play),
  Pitch (up to an octave; mirror, once or on every repeat), filter routing, auto mute of self-oscillation.
- **Output**: Mix (up to 50 % the guitar stays full; 100 % on a send track), Wet level, Width, Balance, levels and
  pans.

**Modulation** (the panel at the bottom): add a source with **+** (4 XLFOs, which are LFOs or step sequencers; 2
envelopes; 2 envelope followers; 2 MIDI sources; 6 XY pads), then **drag its dot onto any control** of the Delay or the
Reverb. A modulated control shows a dot by its name; click the name to see its slots, right-click to add or remove.
Each slot has an Amount (-100 ... 100 %). Up to 24 slots.

---

## 8. Reverb

The room your guitar plays in: from a small ambience to a cathedral, with EQs for how long and how bright it rings.

![The Reverb tab: the blue Decay Rate EQ and the yellow Post EQ over the spectrum, the controls below](images/reverb.png)

**Styles:** **Modern** (natural rooms and halls), **Vintage** (early digital reverbs, always moving a little),
**Plate** (fast, dense, bright), **Chamber** (a hard-walled echo chamber), **Spring** (the spring tank of a guitar amp,
with its "drip"), **Shimmer** (a big hall whose tail climbs in pitch).

| Control | What it does |
|---|---|
| **Space** | The size of the room and how long it rings, together: 0.2 s (small ambience) to 10 s (cathedral). Click the word **Space** for rooms to jump to. |
| **Decay** | Rings shorter or longer than Space sets (25 ... 400 %). |
| **Predelay** | The gap before the reverb starts (also synced to the tempo). A little keeps the guitar clear in front. |
| **Character / Thickness / Distance / Brightness / Width** | Movement and early reflections; density; how far away the guitar sits; how fast the highs die out; stereo width. |
| **Mix** | Reverb against the dry guitar. 100 % on a send track. |
| **Ducking** | The reverb gets quieter while you play and blooms in the gaps. |
| **Auto Gate / Gate hold** | Cuts the reverb after the playing stops (good on tight rhythm parts). |
| **Freeze** | Holds the tail forever and lets no new sound in. Click again to let it go. |
| **Shimmer / Shim. pitch** | Shimmer style: how much of the tail climbs, and by how much (+12 = an octave). |
| **Input / Output** | Levels (Alt+drag one: the other moves the opposite way, so the loudness stays). |

**The view:** the spectrum coming out (Pre+Post also shows what goes in), how long the reverb rings at each frequency,
the blue **Decay Rate EQ** (makes the reverb ring longer or shorter around a frequency) and the yellow **Post EQ**
(the tone of the reverb). Choose which EQ to edit with the buttons above the view. Double-click to add a band, drag
to move it, the mouse wheel for width, right-click for more. **Piano** shows a keyboard and makes dragged bands snap to
notes.

**Impulse responses:** drop a WAV or AIFF impulse response of a real room on the window (or use Import IR in the
preset list). The reverb is set to sound like it, as normal settings you can still change.

---

## 9. Studio render

For a recorded DI track, Studio render gives the best-quality transpose. It works on the whole recording at once
(not in real time), so it can follow every overtone from its pick to its end.

![The Studio render tab: drop the DI recording, then Render](images/studio-render.png)

1. Set **Transpose** (and Fine, Tone match) on the Transpose & Doubler tab.
2. On the **Studio render** tab, drop the DI recording (WAV, AIFF or FLAC), or drag the clip from Ableton onto it.
3. Click **Render**. It takes about as long as the recording.
4. Drag the result back onto a track. **Save to** chooses the folder; **Show in folder** opens it.

Tip: play your part through the Live transpose (or dry), then render the DI here for the final take.

---

## 10. Delay (latency) and CPU

A section only adds delay **while it is on and doing something**. Off, at 0 semitones, or with the plugin bypassed,
it adds none. Ableton makes up for the delay automatically, so your tracks stay in time.

| Section | Delay while on |
|---|---|
| Compressor | None, unless Max lookahead (adds that much) or Oversampling (a little) is on |
| Transpose | 2 ms down, 7 ms up |
| Doubler | 0.25 ms (Live mode), about 0.7 s (Studio mode) |
| Delay, Reverb | None |

When the delay changes (a section with delay switched on or off), Ableton moves the track to stay in time.
For playing live through the plugin, keep the sections with delay to what you need.

**CPU:** a section that is off uses no CPU, and so does a view that is off or not showing. The Compressor's heaviest
settings are its feedback styles (Vari-Mu, Classic, Tube Opto) with high oversampling.

---

## 11. Questions and problems

**The Doubler, Delay or Reverb does nothing.** They need a stereo track. In Ableton every track is stereo; in other
hosts check that the track is not mono.

**The Compressor's External source does nothing.** Choose the side-chain track in Ableton (the **Sidechain** button
at the top of the device, then **Audio From**). Without a side chain it hears silence.

**The output is never louder than -0.3 dB.** The safety limiter is on (Size menu). It catches very high feedback and
self-oscillating filters. It never makes anything louder: below -0.3 dB it does nothing at all, and above it, it only
turns the peaks down. Switch it off if you want.

**My MIDI controller does not move anything.** In Ableton, a MIDI track's **MIDI To** must be this track, Guitar Tools.
Then use **MIDI Learn** in the header.

**Where are my presets?** `Documents\Kursat\Guitar Tools\Presets` (or the folder you chose). Your own presets are in
the `User` folder, section presets in `Sections`.

**The window is too small or too big.** Use the **Size** menu in the header, or drag the window's corner. New
instances open at the last size.
