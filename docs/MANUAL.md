# Guitar Tools manual

Guitar Tools is a VST3 plugin for guitar, made for Ableton Live on Windows. It has eight sections. The sound goes
through them in this order:

**Compressor → Envelope filter → Transpose → Fuzz → Doubler → Tremolo → Delay ⇄ Reverb**

(A switch on the Delay tab puts the Delay before or after the Reverb.)

![The sound goes through the Compressor, Envelope filter, Transpose, Fuzz, Doubler, Tremolo, then Delay and Reverb in either order, then the safety limiter](images/signal-chain.svg)

Every control has a tooltip: hold the mouse over it for a short explanation. This manual explains the same things
with more room, and gives tips on what to use when.

---

## Contents

1. [Install and first steps](#1-install-and-first-steps)
2. [Things that work the same everywhere](#2-things-that-work-the-same-everywhere)
3. [The header](#3-the-header)
4. [Compressor](#4-compressor)
5. [Envelope filter](#5-envelope-filter)
6. [Transpose](#6-transpose)
7. [Fuzz](#7-fuzz)
8. [Doubler](#8-doubler)
9. [Tremolo](#9-tremolo)
10. [Delay](#10-delay)
11. [Reverb](#11-reverb)
12. [Studio render](#12-studio-render)
13. [Delay (latency) and CPU](#13-delay-latency-and-cpu)
14. [Questions and problems](#14-questions-and-problems)

---

## 1. Install and first steps

1. Run the setup file from the [Releases page](https://github.com/kuzunlu/guitar-transpose/releases).
   Windows may warn that the installer is not signed: choose **More info → Run anyway**.
2. In Ableton: **Options → Preferences → Plug-ins → Rescan**. The plugin shows up under **Kursat**, as
   **Guitar Tools**.
3. Put it on your guitar track, **after your amp sim**. (For the Fuzz, see [where to put it](#where-to-put-it).) Use a **stereo** track: the Doubler, Delay and Reverb need
   stereo (in Ableton every audio track is stereo, so this is normal).
4. Every section starts switched off (Transpose is on, but at 0 semitones it does nothing). Switch on what you need
   with the power button at the top of each tab.

---

## 2. Things that work the same everywhere

**On/off.** Each section has a big on/off button with a power sign and its name, at the top left of its tab. Yellow
= on. A section that is off and has faded out uses **no CPU** and adds
**no delay**. Switching on or off fades softly over 20 ms, so it never clicks.

**Changing a value.** Each knob shows its name above and its value below, including units such as st (semitones),
cents, Hz, ms, dB and %. The white ticks around it
mark the range (the long ones: the start, the middle and the end). The **yellow tick** marks its starting value. The
glowing green line points at the value now.
- Drag a knob: **right or up** = more, **left or down** = less. You can start anywhere on the knob; clicking does
  not make it jump. Hold **Shift** while you start dragging to move 10 times finer (also for the mouse wheel or a
  two-finger swipe on a touchpad).
- **Double-click** (or double-tap) a knob, or **Ctrl+click** it: back to its starting value (the yellow tick).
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

1. Switch on **Compressor** (the power button).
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
| **Up thresh. / Up ratio** | The **Upward stage**, with every style: sounds quieter than the up threshold are lifted. Up ratio 1:1 = off. 2:1 = 10 dB under the up threshold comes out 5 dB under. It lifts noise too; the Floor stops that. |
| **Floor** | Keeps the hiss between notes from getting louder. A compressor turns everything up to make up for the loud notes it turned down (make-up gain), and the Upward stage lifts quiet sounds: hiss gets both. While your guitar is quieter than the Floor, it gets no make-up and no lift, so hiss comes out at the level it went in. Notes above it are not touched. Set it a few dB above your amp sim's hiss (-60 dB suits most; with a noisy high-gain amp try -50). At the bottom: off. Projects saved before 0.5.3 open with it off. |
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

## 5. Envelope filter

A filter that moves. It makes the "wah" and "quack" sounds of funk and of wah pedals. Three things can move it:

- **Envelope**: your playing. Pick hard and the filter opens; as the note dies away it closes again. This is the
  classic envelope filter (also called an auto wah or touch wah).
- **LFO**: a steady wave, so the filter sweeps up and down by itself, also in time with the song.
- **Pedal**: one control, **Pedal**. Link it to an expression pedal with MIDI Learn and it works like a wah pedal.

It comes right after the Compressor, so it hears your playing before the pitch shift and the effects. It adds no
delay, and it works on mono tracks too.

![The Envelope filter tab with numbered parts](images/envelope-filter.png)

1. **The header row**: on/off, Control (Envelope, LFO or Pedal), Presets, View and the section meter.
2. **The filter's curve right now.** The shaded band is the sweep range, from **From** to **To**. The thin line is
   where the filter sits at this moment. The curve shows which sounds get louder (above the middle line) and which
   get quieter (below it).
3. **The last 3 seconds**: where the filter was. Low in the strip = near the low end of the range.
4. **The envelope bar**: how hard you play, after Sensitivity. Full = the filter goes all the way.
5. **The controls.** Controls that do nothing with the current Control are dimmed.

### Quick start

1. Switch on **Envelope Filter** (the power button). Control **Envelope**, Type **Low pass**.
2. Play. Watch the **envelope bar**. Set **Sensitivity** so your hardest picks fill it and soft notes reach about
   halfway.
3. Set **From** (where it rests) and **To** (where a hard pick takes it). 300 Hz to 2500 Hz is a good start.
4. More **Resonance** = a sharper, more vocal "quack". Short **Attack** = a snappy start; longer **Release** = a
   slower close.

### How it moves

![Control Envelope: a hard pick opens the filter all the way to To, a soft pick part of the way; between notes it rests at From](images/envelope-sweep.svg)

The envelope follows how loud you play. **Attack** sets how fast it rises when you pick, **Release** how fast it
falls as the note dies. The filter moves between **From** and **To** with it. With **Direction Down** it is the other
way round: a hard pick moves it toward From.

### The controls

| Control | What it does |
|---|---|
| **Type** | **Wah**: a narrow, vocal peak, like a wah pedal. **Low pass**: lets the lows through and cuts the highs: the classic envelope filter. **Band pass**: only a band around the filter: thin and nasal. **High pass**: takes the lows away. **Peak**: lifts a band and leaves the rest. **Notch**: cuts a narrow band: a hollow, phaser-like sound. |
| **Slope** | 12 dB: gentle. 24 dB: steeper, a stronger effect. Only for Low pass, Band pass and High pass. |
| **Resonance** | A peak at the filter's frequency. More = sharper and more vocal. High settings get loud: watch the meter. |
| **Drive** | Dirt before the filter: soft clipping that adds grit and sustain. 0 = clean. |
| **Mix** | How much filtered sound against the original. Below 100 % some of the plain guitar stays in. |
| **From** | Where the filter sits when you are not playing (Envelope), at the bottom of the wave (LFO), or with the pedal back (Pedal). |
| **To** | Where a hard pick takes it (Envelope), the top of the wave (LFO), or the pedal down (Pedal). It may be lower than From: then it sweeps down. |
| **Pedal** | With Control Pedal: where the filter sits between From and To. |
| **Output** | The level coming out of the section. |
| **Sensitivity** | How much your playing moves the filter (Envelope). Turn it up for a quiet guitar or soft playing; down if the filter always goes all the way. |
| **Attack** | How fast the filter opens when you pick. Short = a sharp "quack"; long = a slow swell. |
| **Release** | How fast it closes again as the note gets quieter. |
| **Direction** | **Up**: playing harder moves the filter toward To. **Down**: toward From, so loud notes sound darker. |
| **LFO shape** | The form of the wave (Control LFO): Sine, Triangle, Square, Ramp up, Ramp down, Random. Random jumps to a new place every cycle: the "talking robot" sound. |
| **LFO smooth** | Rounds the steps of Square, the ramps and Random. 0 % = hard jumps (still without clicks), 100 % = slow glides. Not used by Sine and Triangle. |
| **LFO rate** | Sweeps per second (Hz). Not used while LFO sync is on. |
| **LFO sync** | Locks the sweep to the song's tempo: one cycle every this note value (D = dotted, T = triplet). While the song plays, the sweep sits on the beat. |
| **LFO phase** | Where in the wave the sweep starts. With LFO sync: where it sits against the beat. |
| **Stereo** | How far the right side's wave runs ahead of the left. 180 = while one side is open, the other is closed. |

### Play it with a wah pedal

1. Choose Control **Pedal** and Type **Wah**. From about 400 Hz, To about 2200 Hz.
2. Click **MIDI Learn** in the header and choose **Learn**. Move the **Pedal** knob, then move your expression pedal.
3. The pedal now moves the filter. (In Ableton, the MIDI track's **MIDI To** must be this track.)

### Recipes

| Sound | Settings |
|---|---|
| **Funk quack** | Envelope, Low pass, Resonance 70 %, From 300 Hz, To 2500 Hz, Attack 3 ms, Release 120 ms. |
| **Bass-heavy synth** | Envelope, Low pass, Slope 24 dB, Resonance 50 %, From 150 Hz, To 1500 Hz, Drive 6 dB. |
| **Auto wah in time** | LFO, Wah, LFO sync 1/2 (or 1/4), From 450 Hz, To 1800 Hz. |
| **Dark on hard picks** | Envelope, Low pass, Direction Down, From 4000 Hz, To 600 Hz. |
| **Stereo swirl** | LFO, Notch, LFO rate 0.5 Hz, Stereo 180, From 300 Hz, To 3000 Hz. |
| **Duck quack** | Envelope, Wah, Resonance 70 %, From 300 Hz, To 2000 Hz, Attack 2 ms, Release 200 ms, Sensitivity +6 dB, **Mix 50 %**. Half of the plain guitar stays in, so the quack sits on top of a full note: a vocal, talking sound. |
| **Synth talk** | Envelope, Low pass, Slope 24 dB, Resonance 80 %, From 200 Hz, To 2500 Hz, Drive 6 dB, Release 250 ms. |
| **Robot steps** | LFO, Low pass, Slope 24 dB, Resonance 80 %, LFO shape Random, LFO smooth 0 %, LFO sync 1/16, From 300 Hz, To 3000 Hz. The filter jumps to a new place on every 16th note. |

For the duck quack, set **Sensitivity** first: a normal pick should fill most of the envelope bar. Then move **Release**:
shorter = a short "quack", longer = a slow "waow".

Factory presets: **Funk Quack**, **Auto Wah**, **Wah Pedal**, **Duck Quack**, **Synth Talk** and **Robot Steps**.

---

## 6. Transpose

Shifts the guitar up or down in pitch, so you can play in a lower tuning without retuning. Made for 6- and 7-string
guitar. (Beta.)

![The Transpose & Doubler tab: Transpose on the left, the Doubler on the right, the Doubler's view below](images/transpose-doubler.png)

| Control | What it does |
|---|---|
| **Transpose** | Semitones up or down. -2 = one whole step down (E standard to D standard). |
| **Fine** | A small extra shift in cents (100 cents = 1 semitone). |
| **Mix** | 100 % = only the shifted guitar. Up to 50 % the original stays at full level and only the shifted guitar comes up (50 % = both at full level: a harmony); above 50 % the original gets quieter. |
| **Output** | The volume after the section. |
| **Tone match / Pickup / Resonance / Learn** | A shifter moves your pickup's tone peak down with the notes, which sounds dull and woolly. Tone match puts it back. Click **Learn** and play for about 20 seconds (single notes and chords all over the neck, with the pickup you use): it sets Pickup and Resonance for your guitar once. |

For bends and vibrato, try **Mix 100%** on a clean guitar signal before the amp sim. When the engine hears a clear
repeating note, it follows each cycle as the pitch moves. It switches back to tracking several pitches for chords.
Overlapping strings, very low notes and heavy distortion can make the bend harder to follow.

The live shift adds 2 ms down and 7 ms up. With both Transpose and Fine at zero, or with the section off, it adds no delay.
For the best quality on a recorded part, use [Studio render](#12-studio-render).

---

## 7. Fuzz

A warm fuzz pedal. Fuzz is the strongest kind of distortion: it cuts the top and bottom off the guitar's wave until it
is almost square. That gives long sustain and many overtones.

What makes this one different:

- **The warmth stays.** Warm fuzz has strong *even* overtones (the octave above your note). In most fuzzes they come
  and go with how hard you play. Here they keep the share you set, from the pick to the end of the note.
- **It can bloom.** A note can start tight and grow warmer while it rings.
- **Chords stay clear.** Clarity fuzzes the low, middle and high notes of a chord apart from each other.

![The Fuzz tab: the header row, the wave and the last 3 seconds, and the controls](images/fuzz.png)

The view shows your guitar's wave in blue and the fuzz in yellow, both at full height. On the right are the last 3
seconds: how loud you play (blue) and how much warmth there is (yellow). When yellow reaches the top, Starve has choked the
note. It is dark while the gate is closed.

### Where to put it

A fuzz belongs **before** the amp:

- **Before your amp sim:** put Guitar Tools in front of it and switch **Speaker off**. The amp sim has its own speaker. If you
  also use the Doubler, Delay or Reverb, put a second Guitar Tools after the amp sim for those.
- **Without an amp sim:** leave **Speaker on**. It takes away the fizz, like a real guitar speaker.
- **After your amp sim:** this works too, best with a clean amp and Speaker on.

Inside the plugin it comes after Transpose, because Transpose needs the clean guitar to follow your notes.

### Quick start

1. Switch on **Fuzz** (the power button). Voice **Velvet**.
2. Set **Fuzz** for how much dirt and sustain you want.
3. Turn **Warmth** up for a rounder sound, down for a buzzier one.
4. Play a chord. If it is muddy, turn up **Clarity** and **Tight**.
5. Make it darker or brighter with **Tone**.

### Voices

| Voice | Sound |
|---|---|
| **Velvet** | One soft clipping stage. Round and smooth. |
| **Wool** | Two stages with the highs taken out between them, and less mids. Thick, with long sustain. |
| **Rasp** | The highs are pushed into two harder stages. Bright and biting. |
| **Octave** | Adds a note one octave higher. It is clearest on single notes above the 7th fret, with the neck pickup. Chords get wild. |

### The controls

| Control | What it does |
|---|---|
| **Fuzz** | How hard the guitar is pushed into the clipping. The volume stays about the same. |
| **Warmth** | How much even overtone there is. 0 % (with Bloom at 0 % too) = none: hollow and buzzy. |
| **Bloom** | Extra warmth that grows while a note rings. It starts again at every pick. |
| **Bloom time** | How long the bloom takes to come in. |
| **Touch** | Playing softer, or turning down your guitar's volume, also turns the fuzz down, so it cleans up. 0 % = always full fuzz. |
| **Clarity** | Fuzzes the parts of a chord apart from each other. 0 % = all together, like a normal pedal. |
| **Tight** | Takes the lows away before the fuzz. Higher = tighter riffs and palm mutes. |
| **Body** | The clean lows of your guitar, mixed in under the fuzz. With Tight turned up: a tight fuzz with a full bottom. |
| **Starve** | Like a dying battery: notes get thin and spluttery as they fade, then choke. |
| **Pickup load** | An old fuzz weighs down the pickup, so it loses highs *before* the fuzz. That makes the fuzz smoother. |
| **Tone** | Takes the highs away *after* the fuzz. Lower = darker. |
| **Mids** | The middle, around 650 Hz. Less = scooped. More = it cuts through a mix. |
| **Speaker** | A guitar speaker's sound. Switch it off when an amp sim comes after the plugin. |
| **Input** | Turn it up for a quiet guitar. Touch and Starve count from a normal pick at about -12 dB. |
| **Gate** | Below this level the fuzz closes, so it does not lift hiss and hum between notes. If notes are cut off too early, turn it down. -100 = off. |
| **Mix** | 100 % = only the fuzz. Lower values blend in the clean guitar. |
| **Output** | The level coming out of the section. |

### Recipes

| Sound | Settings |
|---|---|
| **Warm and smooth** | Velvet, Fuzz 60 %, Warmth 60 %, Pickup load 45 %, Tone 3800 Hz. |
| **Lead that opens up** | Velvet, Fuzz 80 %, Warmth 20 %, Bloom 90 %, Bloom time 900 ms, Touch 0 %. |
| **Wall of chords** | Wool, Fuzz 75 %, Clarity 80 %, Body 40 %. |
| **Tight riffs** | Rasp, Tight 160 Hz, Body 45 %, Clarity 60 %, Touch 0 %. |
| **Dying battery** | Velvet, Starve 75 %, Body 0 %, Touch 0 %. |
| **Clean to fuzz with your fingers** | Velvet, Touch 100 %, Fuzz 55 %. Pick softly for clean, hard for fuzz. |

Factory presets: **Warm Fuzz**, **Blooming Lead**, **Wool Wall**, **Tight Rasp**, **Octave Fuzz**, **Dying Battery** and
**Clean-up Fuzz**.

---

## 8. Doubler

Simulates several performances from one recording. A detected pick sets the timing of each take, including the
original. Each copy gets a slightly different attack, tone, level and tuning. Sustained notes keep their timing
until the next pick, apart from the small movement caused by fine tuning.

1. Switch on **Doubler** (the power button). **Takes = 2** (double) is the main feature. 4 (quad) is beta and can sound a bit phasey.
2. Click **New takes** until you like it. The same setting always sounds the same, and it is saved with the project.
3. For a tight double, try **Timing 8 ms**, **Pitch 4–6 cents**, **Wander 0–1 cent** and **Decorrelation 100%**.
   If you hear a second attack, reduce Timing. If long notes sound like chorus, reduce Wander first, then Pitch.

| Control | What it does |
|---|---|
| **Doubler mode** | Use **Live** while playing (12 samples, 0.25 ms at 48 kHz). **Studio** listens ahead for picks and allows early and late takes. Ableton compensates for its roughly 0.7 s delay on playback. This menu only affects the Doubler. |
| **Timing / Jitter / Drift** | How late a take may land (tight players 3-8 ms, loose 15-25 ms), how much that changes from note to note, and how fast the player rushes or drags over several notes. |
| **Pitch / Pitch jitter / Wander** | How far a copy may start sharp or flat, how much that changes per note, and slow movement on held notes. The initial pitch difference settles towards 30% of its starting value. |
| **Level / Tone** | How much louder or softer, brighter or darker a copy may play each note. |
| **Decorrelation** | Varies the balance and phase of each copy's overtones at the pick. Studio also lets individual overtones drift. Keep it high for 4 takes. |
| **Width** | 100 % = takes panned hard left and right. 0 % = all in the middle. |
| **Copies level** | The copies' volume against the original. |

**The view:** the **Stage** (one speaker per take, how late it plays and its pitch), the **Takes** (the last 3 seconds
of every take; each pick is blue when that take came early, orange when late) and **Mono** (does it hold up when
summed to mono).

---

## 9. Tremolo

The volume goes up and down in a steady pulse, like the tremolo of an old amp. It comes after the Doubler and before
the Delay and Reverb, so the echoes and the room repeat the pulsing. It adds no delay, and it works on mono tracks
too (Pan then works like Standard).

![The Tremolo tab with numbered parts, Type Harmonic](images/tremolo.png)

1. **The header row**: on/off, Type, Presets, View and the section meter.
2. **One cycle** of the wave as a volume curve: at the top = full volume. The dots show where each side is now
   (yellow: left, blue: right). With Harmonic: yellow is the lows, blue the highs.
3. **The volume of the last 3 seconds.** The small ticks at the bottom are the picks it heard (used by Restart on
   pick and Rise).
4. **The controls.** Controls that do nothing with the current settings are dimmed.
5. **The Harmonic settings.** They show only with Type Harmonic.

### Quick start

1. Switch on **Tremolo** (the power button). Type **Standard**, Shape **Sine**.
2. **Rate** sets the speed (4-6 Hz is the classic amp sound), **Depth** how deep it goes (50-70 %).
3. To play in time with the song, pick a note value in **Sync** (1/8 or 1/16 are common).
4. Try **Harmonic** for the swirling sound of some 1960s amps.

### Types

| Type | What it sounds like |
|---|---|
| **Standard** | A clean volume pulse. The volume follows the wave exactly. |
| **Optical** | Like amps with a lamp and a light cell. The volume drops fast and comes back slowly: a soft, round throb. |
| **Bias** | Like a tube amp's bias tremolo. The volume moves in steps that sound even to the ear (in dB), so the quiet part is shorter and sharper. The loud part gets a little warmth. |
| **Harmonic** | The sound is split into lows and highs, and they take turns: when the lows are loud, the highs are quiet, and the other way round. The total level hardly changes, so it sounds like a swirl, almost like a phaser, more than a volume pulse. |
| **Pan** | The sound moves between left and right instead of up and down in volume. The total loudness stays the same. On a mono track it works like Standard. |

### Harmonic tremolo

The Harmonic type has its own three settings (5 in the picture):

| Control | What it does |
|---|---|
| **Crossover** | Where the sound is split into lows and highs. 500-1000 Hz is the classic sound. Lower: more of the guitar moves with the highs. |
| **Split** | **Vintage**: a gentle split (12 dB per octave). The lows and highs overlap, like the old amps: softer and warmer. **Clean**: a sharp split (24 dB per octave): a clearer, more obvious swirl. |
| **Balance** | Where the movement is. 0 = the lows and highs move the same amount. Toward -100 %: only the lows move. Toward +100 %: only the highs move. |

With the lows and highs added back together, nothing is lost: at Depth 0 the sound is exactly as it went in (only
its phase changes a little, which you cannot hear).

### The controls

| Control | What it does |
|---|---|
| **Rate** | Pulses per second (Hz). Not used while Sync is on. |
| **Sync** | Locks the pulse to the song's tempo: one cycle every this note value (D = dotted, T = triplet). While the song plays, the pulse sits on the beat. Off: Rate sets the speed. |
| **Depth** | How far the volume goes down. 0 % = no change. 100 % = down to silence. |
| **Shape** | **Sine**: smooth and round. **Triangle**: even up and down. **Square**: on/off, a choppy stutter. **Ramp up**: fades in, then drops. **Ramp down**: drops, then fades out. **Random**: a new level every cycle. |
| **Smooth** | Rounds the hard edges of Square, the ramps and Random. 0 % = hard chops, 100 % = soft. |
| **Symmetry** | Moves the quietest point earlier (-) or later (+) in the cycle. With Square it changes how long the sound stays on. |
| **Phase** | Where in the wave the pulse starts. With Sync: where it sits against the beat. With Restart on pick: where it starts at each pick. |
| **Stereo** | How far the right side runs ahead of the left. 0 = both together. 180 = they take turns. Not used by Pan. |
| **Output** | The level coming out of the section. |
| **Restart on pick** | The wave starts again from its top at every pick, so every note gets the same pulse. With Sync, the pulse then no longer sits on the beat, but its speed still follows the tempo. |
| **Rise** | After each pick, the depth grows from nothing to full over this time. The note starts clean and the tremolo comes in. 0 = off. |
| **Sensitivity** | How loud your playing counts for the pick detection and the two Dynamics controls. Turn it up for a quiet guitar. |
| **Dyn > Depth** | **+**: the harder you play, the deeper the tremolo. **-**: the harder you play, the less tremolo, so it comes in as the note dies away. |
| **Dyn > Rate** | **+**: the harder you play, the faster the pulse (up to 4 times). **-**: slower. Not used while Sync is on. |

### Recipes

| Sound | Settings |
|---|---|
| **Classic amp tremolo** | Standard, Sine, Rate 5.5 Hz, Depth 60 %. |
| **Vintage harmonic** | Harmonic, Sine, Rate 4.5 Hz, Depth 85 %, Crossover 650 Hz, Split Vintage. |
| **Soft throb** | Optical, Square, Smooth 30 %, Rate 3.5 Hz, Depth 70 %. |
| **Stutter in time** | Standard, Square, Smooth 5 %, Depth 100 %, Sync 1/16. |
| **Stereo movement** | Pan, Sine, Depth 70 %, Sync 1/4. Or Standard with Stereo 180. |
| **Tremolo on the tail only** | Standard, Depth 80 %, Dyn > Depth -100 %: notes start clean and pulse as they fade. |
| **Swell in** | Standard, Restart on pick on, Rise 800 ms: each note starts still and the pulse grows. |

Factory presets: **Classic Tremolo**, **Harmonic Tremolo**, **Opto Throb**, **Stereo Pan** and **Stutter 1/16**.

---

## 10. Delay

A delay plays your guitar again a moment later: an **echo**. The echo can come back again and again, each time a
little quieter: the **repeats**. This tab goes from a single short slapback to rhythmic patterns, old tape and
analog sounds, and moving, changing echoes.

![The Delay tab with numbered parts](images/delay.png)

1. **The header row**: on/off, Mode, Style, Freeze, Reverse, Tap, the order of Delay and Reverb, the analyzer, EQ,
   View.
2. **The echo view**: every echo you hear. Click **Taps** to edit extra echoes instead.
3. **The filter view**: the six filters on the repeats.
4. **The small tabs**: Time, Taps, Style, Tone, Effects and Output. The controls below change with them.
5. **The controls** of the small tab you chose.
6. **Modulation**: things that move controls by themselves (LFOs, envelopes, MIDI, XY pads).

### How a delay works

![Inside the Delay: the guitar goes into the delay line; what comes out goes once through the "on the way out" stage and the EQ to the Mix, and also round the loop back into the line; the dry guitar goes round everything to the Mix](images/delay-flow.svg)

- The **delay line** holds the sound for the **Time** you set, then lets it out: that is the first echo.
- Part of what comes out goes **back into the line**: that is the **feedback**. It comes out again one Time later
  (the second repeat), goes back in again, and so on. **Feedback** sets how much goes back: 0 % = one echo only,
  50 % = each repeat half as loud, 100 % = the repeats never fade.
- On its way back, every repeat passes **the loop**: the Style (tape, analog...), the Tone EQ, the filters, Pitch and
  Diffusion. Because a repeat goes round again and again, the loop changes it **a little more every time**. That is
  why tape echoes get darker and darker: the High cut takes a little more off on every pass.
- Some effects can also work **once, on the way out** instead ("Pitch after", "Diffusion after", and the EQ):
  then every echo gets the same treatment, and the repeats do not change more and more.
- Your **dry guitar** never goes through any of this. Only **Mix** and the Input/Output levels touch it.

### Quick start

1. Switch on **Delay** (the power button).
2. Pick a **Style**. *Clean Digital* for clear echoes, *Studio Tape* or *Bucket Brigade* for warm ones.
3. On the **Time** tab, set **Sync** to *1/4* (one echo per beat) or *1/8* with Note *Dotted* (the popular "dotted
   eighth" rhythm). Or leave Sync Off and set **Time** in milliseconds.
4. Set **Feedback** to 25-40 % for a few repeats.
5. On the **Output** tab, set **Mix** to 20-35 %. Higher, and the echoes start to cover your playing.

### The header row

| Control | What it does |
|---|---|
| **Delay** | On/off. Off, it uses no CPU. Switched on again, it starts empty. |
| **Mode** | **Single**: one echo time. **Dual**: each side (left, right) has its own time. **Ping-Pong**: the echoes jump between left and right. **Rhythm**: a pattern of echoes that you draw (see Taps). |
| **Style** | The sound of the echoes: 33 styles (see the table below). A style sets the Style and Tone tabs. Change those afterwards to make your own. |
| **Freeze** | Click: no new sound goes in, and what is in the delay repeats forever. Click again to let go. Play over the frozen loop. |
| **Reverse** | Every echo plays backwards. |
| **Tap** | Click it a few times in time with the song: the delay time follows your clicks (when Sync is Off). |
| **Order** | *Delay, then Reverb*: the echoes go into the room (the usual choice). *Reverb, then Delay*: the room itself is repeated. |
| **Analyzer** | The spectrum in the filter view: *Post* (what comes out), *Pre+Post* (also what goes in, dim), *Off*. |
| **EQ** | Shows the echoes' EQ in place of the echo and filter views (see [EQ](#eq-the-eq-button)). Click again to go back. |
| **View** | Off: the views stop drawing and measuring, so they use no CPU. |
| **Delay presets** (by the small tabs) | Saves or loads only the Delay's settings, with its modulation. |

### The views

**Echoes** (left, normal). The input on the far left, then every repeat as a bar: the left side above the middle
line, the right side below it. A bar lights up when the sound it repeats passes by.
- **Drag** left/right: the time. Drag up/down: the feedback.

**Taps** (click **Taps**). Taps are **extra echoes inside one delay time**. The main echo is the bar at 100 %
(the end). A tap at 50 % is an extra echo halfway to it. Taps are repeated by the feedback together with the main
echo, so a few taps make a rhythm that keeps going. In **Rhythm** mode the taps *are* the pattern.
- **Double-click**: a new tap. **Drag**: where it is (left/right) and how loud (up/down). Shift: off the grid.
- **Ctrl+drag** left/right: its pan. **Alt+click**: delete it. Ctrl+click or drag a rectangle: select several.
- **Pattern** button (or right-click): ready patterns, random, space evenly, ramps, pan shapes, repeats, and pattern
  files (save and load your own).

**Filters** (right). The curve of the six filters, over the spectrum.
- **Drag a dot**: frequency and gain (for low/high/band pass: the resonance). Shift: finer. Alt: one direction only.
- **Ctrl+drag**: up/down = Q (how narrow), left/right = pan (the left and right lines get different frequencies).
- **Mouse wheel**: the slope or Q. Ctrl+wheel: the gain.
- **Double-click** empty space (or drag the curve): a new filter. Near the left edge: a high pass. Near the right
  edge: a low pass. At the bottom: a notch.
- **Double-click a dot**: type its values. **Alt+click**: bypass. **Right-click**: every option.

### Time tab

| Control | What it does |
|---|---|
| **Time** | The delay time, 1 ms to 4 s. A guide: 0-10 ms = flanging, 10-50 ms = chorus and doubling, 80-200 ms = slapback, 250 ms and up = clear echoes. In Dual and Ping-Pong mode this is the left line (or the "ping"). |
| **Sync** | Locks the time to the song's tempo: a note value from 1/64 to 2 bars. *Off* = use Time in ms. |
| **Note** | Straight, **dotted** (1.5 times as long) or **triplet** (2/3 as long). |
| **Offset** | Stretches the synced time from 50 to 200 %, so the echoes land a little ahead of or behind the beat. |
| **Link times** | The second time follows the first. |
| **Time 2 / Sync 2 / Note 2** | The second time: the right line in Dual mode, the "pong" in Ping-Pong mode. |
| **L/R offset** | Single and Rhythm mode: the right side comes a little later (or the left, with negative values), up to 50 ms. A few ms makes the echo wider; more makes it loose. |
| **Ping starts right** | Ping-Pong: the first echo on the right instead of the left. |
| **Feedback** | How much of each echo comes back as the next repeat: 0 % = one echo, 100 % = the repeats never fade. |
| **Cross** | Where the repeats go. 0 %: each side repeats itself. 50 %: both sides share. 100 %: each side feeds the other (they swap sides on every repeat). |
| **FB balance** | More repeats on the left side (negative) or the right side (positive). |
| **Invert left / right** | Flips the polarity of that side's feedback: hollow, phasey repeats. |
| **Groove** | Every second repeat a little early (shuffle, to the left) or late (swing, to the right), up to a triplet feel. |
| **Feel** | All echoes ahead of the beat (rushing, left) or behind it (laid back, right), up to 50 ms. |
| **Accent** | Repeats take turns loud and soft. Right: the 1st, 3rd, 5th... are louder. Left: the 2nd, 4th... |
| **Prime numbers** | Nudges the times a little so the repeats never ring at one pitch. Good with short times, chorus, flanging and reverb-like sounds. |
| **Channels** | *Left/Right* (normal), or *Mid/Side*: the middle of the stereo sound goes through the first line and the sides through the second. |
| **Time change** | What happens when you move the time while it plays. **Tape**: the pitch bends, like a tape echo speeding up or slowing down. **Fade**: a short crossfade, no bend. |
| **Glide** | Tape: how long a time change takes. Slow = a long, swooping pitch bend. |

### Taps tab

| Control | What it does |
|---|---|
| **Length** | Rhythm mode with Sync: the pattern is 1 to 8 beats long. |
| **Grid** | The grid the taps snap to in the tap view (hold Shift while dragging to turn snapping off). |
| **Main tap / Main level / Main pan** | The line's own echo (the bar at 100 %): on/off, how loud, and where in the stereo picture. Turn it off to hear only your taps. |
| **Shape / Shape amt** | A level curve over all the taps: decay (each quieter), rise (each louder), swell, dip, or a cluster of peaks. The amount says how strongly. |
| **Warp** | Pushes the taps together towards the start (left) or the end (right) of the pattern: speeding up or slowing down rhythms. |

### Style tab

These are the controls that give a style its sound. Choosing a style sets them; change them freely.

| Control | What it does |
|---|---|
| **Saturation** | The kind of grit: Clean, Tape, Warm (tube), Pump, Dirt, and four limiters (Hard, Soft, Warm, Bright). A limiter keeps very high feedback under control. |
| **Loop sat** | Saturation on every repeat: the repeats get warmer and more squashed as they go round. |
| **Output sat** | Saturation once, on the echoes coming out. |
| **Drive** | How hard the echoes hit the saturation. The level stays about the same; the grit changes. |
| **Noise** | Hiss on every repeat, like tape or an old analog delay. |
| **Oversampling** | Off, 2x, 4x, 8x. Only matters with hard drive: it stops harsh, out-of-tune overtones. Costs CPU; leave it off unless you hear harshness. |
| **Low cut** | Takes lows off every repeat: the repeats get thinner as they go. Keeps the low end clean. |
| **High cut** | Takes highs off every repeat: the repeats get darker, like analog and tape echoes. Keeps the echoes behind your playing. |
| **Flutter** | Fast, small pitch wobble, as from the turning parts of a tape machine. 30-40 %: a normal old machine. 50 %: a worn one. 100 %: broken. |
| **Diffusion / Diff. size** | Blurs each echo. Short times turn into a room, long times into a plate or hall. Size: small = subtle, large = more like a reverb. |
| **Wobble / Wobble rate / Wobble shape** | Slow pitch movement, like the "wow" of a tape machine: how deep, how fast, and the shape (triangle, sine, square, smooth random, random steps). A lot of it mangles the sound on purpose. |
| **Spread** | Left: each line wobbles at its own speed. Right: the same speed but opposite (left goes up while right goes down): a chorus. |
| **Wobble repeats** | The wobble is in the loop: it builds up on every repeat. |
| **Wobble output** | The echoes coming out wobble once (vibrato or chorus on the echoes). |
| **Diffusion after** | On: every echo blurred the same. Off: in the loop, every repeat blurrier. |

**The 33 styles:**

| Style | What it sounds like |
|---|---|
| Clean Digital | Clean, clear repeats that sound like the input. |
| Master Tape | High-end tape at full speed: smooth, a little compression, saturates nicely. |
| Studio Tape | Tracking tape at half speed: softer highs that darken with every repeat. |
| Tape Echo | A solid-state tape echo box: present mids, gentle wow and flutter. |
| Space Tape | A multi-head tape echo: warm and gritty, good for dub, howls at high feedback. |
| Modern Tape | A modern tape echo: lots of high mids and grit. |
| Worn Cassette | Cheap tape: bright, very compressed, wobbly. |
| Bucket Brigade | The classic analog guitar pedal: warm, punchy but clean. |
| Chorus Echo | A dark analog echo with chorus on the repeats. |
| Oil Can | An oil-can echo: dark, warbling and wavering. |
| Drum Echo | A magnetic drum echo: warbly and compressed. |
| Rack Analog | A 70s/80s rack analog delay: warm and lightly distorted. |
| 80s Digital | An early studio digital delay: compressed, warm and full. |
| Digital Chorus | The 80s chorus: present and clear, a little grainy. |
| Analog Chorus | A warm all-round chorus. |
| Ensemble | A rich, slow, very wide chorus ensemble. |
| Vibrato | True pitch vibrato on the echoes. |
| Saturated | Strong tape distortion. |
| Fat | Very warm, distorted echoes: a thick bed around the guitar. |
| Telephone | A narrow telephone sound. |
| AM Radio | The squashed, mid-only sound of AM radio. |
| Morning DJ | Very compressed and loud. |
| Shortwave | A far-away radio: very narrow, wavering, noisy. |
| Transmitter | A CB radio: distorted and resonant in the mids. |
| Distressed | Heavily compressed and distorted echoes. |
| Limited | A built-in limiter: good with very high feedback. |
| Distorted | Distortion, and lots of it. |
| Squashed Bands | An odd multi-band squash: scooped mids. |
| Ambient | Distortion and diffusion together: for long feedback and solo lines. |
| Diffused | Every repeat blurs more: reverb-like echoes. |
| Splattered | Short, bright, dense smears. |
| Verbed | Echoes with a cheap reverb after them. |
| Lo-Fi Digital | A cheap early digital delay: grainy and gritty. |

### Tone tab

A three-band EQ for the repeats. **Gain** shapes the **first** echo. **Decay** changes that band **again on every
repeat**, so it adds up: with a High decay of -2 dB, the 5th repeat has gone round 4 more times, so its highs are
8 dB lower than the first echo's.

| Control | What it does |
|---|---|
| **Low freq / Low gain / Low decay** | A low shelf: its frequency, how much the first echo's lows go up or down, and how much more on each repeat (negative = thinner and thinner, positive = fuller). |
| **Mid freq / Mid gain / Mid decay / Mid Q** | A bell in the mids: frequency, gain on the first echo, change per repeat, and width (Q: high = narrow). |
| **High freq / High gain / High decay** | A high shelf: negative decay = darker and darker (the classic analog sound), positive = brighter. |

### Effects tab

| Control | What it does |
|---|---|
| **Lo-Fi** | Lower sample rate and fewer bits on every repeat: from a little grit to total destruction. |
| **Dynamics** | Right: compresses the echoes (up to heavy pumping). Left: a gate that cuts the quiet ends of the echoes. |
| **Ducking** | The echoes get quieter **while you play** and come up in the gaps. Lets you use lots of delay without blurring fast playing. Up to 24 dB. |
| **Duck release** | How fast the echoes come back up after you stop playing. |
| **Pitch** | Shifts the echoes up to an octave down or up. In the loop, every repeat climbs (or falls) again: a staircase of pitches. While Pitch is on, times are at least 45 ms. |
| **Mirror right** | The right side shifts the other way. A small shift (like 0.1) gives a wide chorus. |
| **Pitch after** | On: the shift happens once, on the way out. Off: in the loop, again on every repeat. |
| **Filter routing** | How the six filters connect. *Serial*: one after the other. *Parallel*: side by side, mixed. *Per channel*: filters 1, 3, 5 on the left line and 2, 4, 6 on the right. |
| **Auto mute** | Resonant filters can ring by themselves (self-oscillation). With Auto mute, they calm down after a second of silence at the input. |

### Output tab

| Control | What it does |
|---|---|
| **Mix** | The echoes against your dry guitar. Up to 50 % the guitar stays at full level and only the echoes come up; above 50 % the guitar gets quieter. Use 100 % when the plugin sits on a send/return track. |
| **Wet level** | The level of the echoes alone. |
| **Width** | 0 %: mono echoes. 100 %: normal. Above 100 %: extra wide. |
| **Balance** | The echoes louder on the left or the right. |
| **Input / Input pan** | The level and left/right balance going into the section (the dry guitar too). |
| **Output / Output pan** | The level and balance coming out of the section. |
| **Trails** | When the Delay is switched off (or the plugin bypassed), the echoes ring out instead of stopping. |

### EQ (the EQ button)

![The Delay with the EQ button on: a low cut, a dip, a lift on the right side and a high cut, over the spectrum of the echoes](images/delay-eq.png)

Click **EQ** in the header: the EQ takes the place of the echo and filter views; click again to go back. It is a
full parametric EQ on the **echoes only**, as they come out. Your dry guitar is never touched. Use it to fit the
echoes into the mix: cut the lows so they do not muddy the bass, dip the range where your guitar sits so the echoes
stay behind it, or roll off the highs.

- Up to **8 bands**. Every band starts off: **click** empty space to add one. Near the left or right edge you get a
  low or high cut, elsewhere a bell. Hold the button down after the click to drag the new band at once.
- **Click a dot**: that band off (an empty ring) or on again. **Double-click a dot**: remove the band.
- **Drag a dot**: frequency (left/right) and gain (up/down). Shift: finer. **Mouse wheel**: Q (how narrow).
- The **power button** right beside the **EQ** button in the header switches the whole EQ off and on, also while the
  echo views show. The bands stay as they are, so you can compare with and without.
- **Right-click** a dot: its type (bell, low/high shelf, low/high cut 6 to 96 dB/oct, notch,
  band pass, tilt shelf, all pass, brickwall cuts), slope, placement (Stereo, Left, Right, Mid, Side) and Remove.
- Behind the curves: the spectrum of the echoes, after the EQ.
- Unlike the filters (which work in the loop), this EQ works **once**: every echo gets the same shape.
- The Reverb has the same EQ, behind the same button, in the same place.

### Modulation

Modulation makes controls move by themselves: a filter that sweeps, a delay time that wobbles, echoes that swell
when you play hard. It has two parts: **sources** (what moves) and **slots** (what they move, and how much).

1. Click **+** and choose a source. Scroll the list on the left to reach all 16 sources.
2. **Drag the source's dot onto any control** of the Delay or the Reverb. That makes a slot.
3. Set the slot's **Amount** (-100 ... 100 % of the control's range). A modulated control shows a dot by its name;
   click the name to see its slots, right-click it to add or remove modulation.

| Source | What it is |
|---|---|
| **XLFO** (up to 4) | A movement that repeats: an LFO or a 1-16 step sequencer. Draw the steps; right-click them for curves, glide and random. |
| **Envelope** (up to 2) | A shape that starts when you play (or on a MIDI note): delay, attack, decay, sustain, hold, release. |
| **Envelope follower** (up to 2) | Follows how loud you play: play harder, the control moves further. |
| **MIDI** (up to 2) | Velocity, pitch bend, mod wheel, aftertouch, or any controller (CC). |
| **XY pad** (up to 6) | A dot you drag by hand (or automate, or MIDI-learn): moves two things at once. |

**XLFO controls:** **Rate** (speed in Hz when not synced), **Sync** (one cycle = a note length of the song),
**Offset** (stretches a synced cycle: 1.5 = dotted, 0.67 = triplet), **Balance** (first half of the steps shorter
or longer), **Phase** (where the cycle starts), **Glide** (hard steps ... smooth), **MIDI** (Retrigger: each note
restarts it; Legato: only the first note of a phrase), **Steps** (1-16), **Snap** (steps on semitones: on Pitch at
100 % it plays notes, like an arpeggiator).

**Envelope controls:** **Trigger** (your playing above the **Threshold**, or MIDI notes), **Delay**, **Attack**,
**Decay**, **Sustain**, **Hold**, **Release**, the three **curves** (fast or slow start), and **Neutral** (0 at the
sustain level: the attack goes above it, the release below).

**Envelope follower controls:** **Attack** and **Release** (how fast it follows), **Gain** (makes it react to
quieter playing), **Mode** (*Envelope* = the level, *Transient* = only the picks).

**MIDI controls:** **Input** (what moves it), **CC** (which controller, with Input = Controller; 64 = sustain pedal),
**Response** (the curve from the MIDI value to the movement).

**Slots:** each has on/off, **Amount**, the **target** (click to choose another control), **Invert** and remove.
**All slots** shows every source's slots; **+ Slot** adds one for the selected source; **XY only** hides everything
but the XY pads. Up to 24 slots.

### Recipes

| Sound | Settings |
|---|---|
| **Slapback** (rockabilly, country) | Single, Sync Off, Time 100-140 ms, Feedback 0-10 %, Mix 25 %. |
| **Dotted eighth** | Sync 1/8, Note Dotted, Feedback 30-40 %, Mix 25-35 %. Play eighth notes and the echoes fill the sixteenths. |
| **Wide stereo echo** | Ping-Pong, Sync 1/4 and Sync 2 1/8, Feedback 35 %. |
| **Ambient wash** | Time 600-800 ms, Feedback 60-75 %, Diffusion 40-60 %, High cut 4-6 kHz, Ducking 40 %. |
| **Dub** | Space Tape, Feedback 85-95 %, Time change Tape; move Time while it plays for pitch swoops. |
| **Chorus** | Analog Chorus or Ensemble, Mix 40-50 %. |
| **Echoes that stay out of the way** | Ducking 30-50 %, and in the EQ a low cut at 150 Hz and a dip of -3 dB around 1-2 kHz. |

---

## 11. Reverb

A reverb is the sound of a room. When you play in a real room, your sound bounces off the walls, the floor and the
ceiling, thousands of times, and those reflections reach your ears a little later and a little quieter. That cloud
of reflections that rings on after each note is the reverb. A small room rings briefly; a church rings for
seconds. This tab gives you any room, from a tiny ambience to a cathedral, plus springs, plates and shimmer.

![The Reverb tab with numbered parts](images/reverb.png)

1. **The header row**: on/off, Style, Freeze, Auto Gate, Trails, Presets, Piano, EQ, View.
2. **The view**: how long the reverb rings at each pitch, the Decay Rate EQ, and the live spectrum.
3. **The EQ button**: shows the reverb's EQ in place of the view.
4. **The controls** are arranged in rows. They cover the room (Space, Decay, Predelay), the sound (Character ... Width), the
   Vintage style (Type, Era, Movement), mix and dynamics (Mix, Ducking, Gate), and levels.

### How a reverb works

- The first reflections arrive a few milliseconds after your note: the **early reflections**. They tell your ear
  how big the room is and how far away you stand. **Distance** and **Character** shape them.
- Then the reflections pile up into a smooth wash that slowly fades: the **tail**. **Space** and **Decay** set how
  long it rings.
- In a real room, the highs die out faster than the lows (air and soft surfaces swallow them). **Brightness** sets
  how fast the highs fade, and the **Decay Rate EQ** lets you set the ring time of any range of pitches.
- **Predelay** is a short gap before the reverb starts. It keeps your playing clear in front, with the room behind it.
- The reverb only adds the room. Your **dry guitar** stays as it is; **Mix** sets how much room you hear.

### Quick start

1. Switch on **Reverb** (the power button).
2. Choose a **Style**: *Modern* for natural rooms, *Plate* for a classic studio sound, *Spring* for an amp's spring
   reverb.
3. Set **Space**: 20-35 for a room, 45-60 for a hall, 70+ for huge spaces.
4. Set **Mix** to 15-30 %. More, and your guitar moves further back into the room.
5. If the reverb blurs fast playing, add **Ducking** (30-50 %) or a little **Predelay** (20-40 ms).

### The header row

| Control | What it does |
|---|---|
| **Reverb** | On/off. Off, it uses no CPU. Switched on again, it starts with an empty room. |
| **Style** | The kind of reverb (see below). |
| **Freeze** | Click: the tail holds forever and no new sound goes in. Play over the frozen pad. Click again to let it go. Character, Brightness, Ducking and Auto Gate still work while frozen. |
| **Auto Gate** | Cuts the reverb off after you stop playing (after the **Gate hold** time), like the gated reverb on 80s drums. It finds its level by itself. Good on tight rhythm parts. |
| **Trails** | When the Reverb is switched off (or the plugin bypassed), the room rings out instead of stopping. |
| **Presets** | Saves or loads only the Reverb's settings. |
| **Piano** | Shows a keyboard under the view. While it shows, bands you drag snap to notes. |
| **EQ** | Shows the reverb's EQ in place of the view (see [EQ](#eq-the-eq-button)). Click again to go back. |
| **View** | Off: the view stops drawing and measuring, so it uses no CPU. |

### Styles

| Style | What it sounds like | Good for |
|---|---|---|
| **Modern** | Natural, realistic rooms and halls, from a small ambience to a cathedral. | Anything; the safe choice. |
| **Vintage** | The early digital reverbs: always moving, lush and wide. Choose its **Type**, **Era** and **Movement** (see [below](#the-vintage-style)). | Lush, 80s-style leads and clean parts. |
| **Plate** | A metal plate reverb: dense from the first moment and bright. As in real steel, the highs arrive just before the lows. | A classic studio sound on guitar and vocals. |
| **Chamber** | A hard-walled echo chamber: dense and smooth, with strong early reflections. | Warm, vintage depth. |
| **Spring** | The spring tank of a guitar amp: every pick comes back as a "drip" (a chirp). Distance softens it. | Surf, rockabilly, clean amp tones. |
| **Shimmer** | A big hall whose tail climbs in pitch, an octave or more. | Ambient pads and swells. |
| **Cloud** | A huge, soft space that swells up slowly behind your guitar. It always rings long. | Ambient playing, slow chords, a bed behind a lead. |
| **Reverse** | Every note swells up, then stops, like a recording played backwards. **Space** and **Decay** set how long the swell is, from 0.06 to 2 seconds. | Dreamy leads, walls of fuzz, intros. |

### The Vintage style

The first digital reverbs could not copy a real room. Their makers sent the sound round a loop of moving delays
instead. The result was not real, but it was beautiful: soft, wide and always moving. **Type**, **Era** and
**Movement** work only in this style; in the other styles they are gray.

| Control | Choices |
|---|---|
| **Type** | **Hall**: big and lush; it opens slowly behind the note. **Plate**: dense from the first moment, no reflections. **Room**: strong reflections and a shorter tail. **Classic**: the only Vintage of versions before 0.8. |
| **Era** | The sound of the machine. **Dark**: the first machines. Warm, nothing above 8.5 kHz, the lows ring longer and the tail has a little grain. **Bright**: the next machines. Open, up to 14.5 kHz, slightly rough. **Clean**: today, full highs and no grain. |
| **Movement** | **Chorus**: even waves, a sweet swirl. **Random**: no pattern, and the pitch stays calmer. Good for held chords and long notes. **Character** sets how much movement there is. |

**Where to start:** Hall, Bright and Chorus for 80s clean parts. Hall, Dark and Random when the reverb must stay behind
a lead. For more swirl, turn **Character** up to 40-60 %.

Projects from before 0.8 that use Vintage open with Classic, Clean and Chorus.

### The controls

**The room**

| Control | What it does |
|---|---|
| **Space** | The size of the room and how long it rings, together: from a small ambience (0.2 s) to a cathedral (10 s). |
| **Decay** | Rings shorter or longer than Space sets: 25 % (a quarter as long) to 400 % (four times as long), without changing the room size. A small room with a long decay sounds unreal on purpose. |
| **Predelay** | The gap before the reverb starts, 0-500 ms. 10-40 ms keeps the attack of your notes clear. |
| **Pre sync / Pre offset** | Locks the predelay to the song tempo (1/4 ... 1/32). The offset stretches it: 150 % = dotted, 67 % = triplet. |

**The sound**

| Control | What it does |
|---|---|
| **Character** | 0 %: clean, with no movement you can hear. 50 %: some movement and stronger early reflections. 100 %: lush and chorus-like. |
| **Thickness** | Low: airy and sparse, you can hear single reflections. High: dense and thick, with a little saturation. |
| **Distance** | How far your guitar is from you in the room. Close: clear early reflections, the room feels near. Far: the reverb builds up slowly and the tail is softer. |
| **Brightness** | How fast the highs die out. Low: dark and warm, the reverb stays behind your playing. High: bright and open. |
| **Width** | 0 %: mono. 50 %: both sides hear both inputs. 100 %: left and right stay apart. Above 100 %: extra wide. |

**Mix and dynamics**

| Control | What it does |
|---|---|
| **Mix** | How much reverb against your dry guitar. Like the Delay: up to 50 % the guitar stays at full level and only the reverb comes up; above 50 % the guitar gets quieter. Use 100 % when the plugin sits on a send/return track. |
| **Ducking** | The reverb gets quieter while you play and blooms in the gaps, so fast parts stay clear. Up to 24 dB. |
| **Gate hold / Gate sync** | How long the Auto Gate stays open after you stop playing, in ms or locked to the tempo. |
| **Shimmer / Shim. pitch** | Shimmer style only: how much of the tail is pitched and fed back in (so it climbs higher and higher), and by how much: +12 = an octave, +7 = a fifth, -12 = an octave down. |

**Levels**

| Control | What it does |
|---|---|
| **Input / Input pan** | The level and left/right balance going into the section. |
| **Output / Output pan** | The level and balance coming out. **Alt+drag** Input or Output: the other one moves the opposite way, so the overall loudness stays the same (drive the reverb harder without getting louder). |

### The view and the Decay Rate EQ

- **The soft shape** shows how long the reverb rings at each pitch (low pitches on the left, high on the right).
  Higher = longer. The text in the corner gives the ring time at 1 kHz.
- **The white line** is the spectrum of the sound coming out, live. Choose **Analyzer**: *Post* (what comes out),
  *Pre+Post* (also what goes in, dim, so you see what the reverb adds), or *Off*.
- **The blue line is the Decay Rate EQ.** It does not change how loud a pitch is; it changes **how long it rings**.
  100 % = as Space and Decay set. Above = longer, below = shorter. Six bands: bell, low shelf, high shelf and notch
  (a notch makes a narrow range ring very short, for example a boomy note of your guitar).

![Left: the EQ makes the highs quieter from the start, and they fade at the same speed. Right: the Decay Rate EQ leaves every sound at its level but makes the highs ring half as long and the lows twice as long](images/reverb-decay.svg)

**Which one do I use?** If the reverb sounds too bright or too boomy all the time, use the **EQ**. If it sounds fine
at first but the tail turns muddy or hissy, use the **Decay Rate EQ**: make the lows (or highs) ring shorter.

**Working with the bands:**
- **Double-click** empty space (or drag the line itself): a new band. At the bottom: a notch.
- **Drag a dot**: frequency (left/right) and ring time (up/down). Shift: finer. Alt: one direction only. Ctrl: width.
- **Mouse wheel** on a dot: width (Q). **Double-click a dot**: type its values. **Alt+click**: bypass.
- **Ctrl+Alt+click**: the next shape. **Ctrl+click** or drag a rectangle: select several, then drag them together
  or press Delete. **Right-click** a dot: all its options.

### EQ (the EQ button)

![The Reverb's EQ: a low cut at 200 Hz and a wide dip around 1.5 kHz over the spectrum of the reverb](images/reverb-eq.png)

A full parametric EQ on the **reverb sound only**. Your dry guitar is never touched. Use it to shape the tone of the
room: cut the lows so the reverb does not muddy the mix, dip the range where your guitar sits so the room stays
behind it, or roll off the highs for a darker room.

- Up to **8 bands**, all off at first: **click** empty space to add one (near the left or right edge: a low or high
  cut).
- **Click a dot**: that band off or on again. **Double-click a dot**: remove it.
- **Drag a dot**: frequency and gain. Shift: finer. **Mouse wheel**: Q (how narrow).
- The **power button** right beside the **EQ** button in the header switches the whole EQ off and on, also from the
  main reverb view; the bands are kept.
- **Right-click** a dot: the type (bell, low/high shelf, low/high cut from 6 to 96 dB/oct, notch, band pass, tilt shelf,
  all pass, brickwall cuts), slope, placement (Stereo, Left, Right, Mid, Side) and Remove.
- Behind the curves: the spectrum of the reverb, after the EQ.
- The Delay tab's modulation can move the bands' frequency, gain and Q.

Projects and presets from before 0.5.2 had a "Post EQ" here; its bands open in this EQ with the same settings.

### Impulse responses

An impulse response is a recording of how a real room (or a hardware reverb) answers one click. Drop a WAV or AIFF
impulse response on the window (or use **Import IR** in the preset list): the reverb sets its own controls so it
sounds like that room, including the Decay Rate EQ and the EQ. They stay normal settings you can change.

### Recipes

| Sound | Settings |
|---|---|
| **A little air** (always on) | Modern, Space 20-25, Mix 10-15 %, Brightness 50. |
| **Clean ballad** | Plate or Modern, Space 45-55, Predelay 30 ms, Mix 20-25 %, EQ low cut at 200 Hz. |
| **Surf** | Spring, Space 35-45, Mix 30-40 %, Distance low for more drip. |
| **Big lead that stays clear** | Modern, Space 60-70, Predelay 1/16 synced, Ducking 40 %, Mix 25 %. |
| **Ambient pad** | Shimmer, Space 80+, Shimmer 40-60 %, Shim. pitch +12, Mix 40 %, Freeze to hold a chord. |
| **80s clean** | Vintage, Hall, Bright, Chorus, Space 70-80, Character 50 %, Predelay 20 ms, Mix 30 %. |
| **Dark hall behind a lead** | Vintage, Hall, Dark, Random, Space 65, Character 40 %, Predelay 30 ms, Mix 25-30 %. |
| **Slow cloud** | Cloud, Space 60, Mix 45 %, Brightness 50, Ducking 25 %. |
| **Reverse lead** | Reverse, Space 55, Mix 50 %. Play long notes and leave gaps. |
| **Backwards fuzz wall** | Fuzz on (Warmth 60 %, Clarity 60 %), Reverse, Space 45, Mix 65 %. |
| **Tight rhythm** | Chamber, Space 30, Auto Gate on, Gate hold 1/8 synced. |

---

## 12. Studio render

For a recorded DI track, Studio render gives the best-quality transpose. It works on the whole recording at once
(not in real time), so it can follow every overtone from its pick to its end.

![The Studio render tab: drop the DI recording, then Render](images/studio-render.png)

1. Set **Transpose** (and Fine, Tone match) on the Transpose & Doubler tab.
2. On the **Studio render** tab, drop the DI recording (WAV, AIFF or FLAC), or drag the clip from Ableton onto it.
3. Click **Render**. It takes about as long as the recording.
4. Drag the result back onto a track. **Save to** chooses the folder; **Show in folder** opens it.

Tip: play your part through the Live transpose (or dry), then render the DI here for the final take.

---

## 13. Delay (latency) and CPU

A section only adds delay **while it is on and doing something**. Off, at 0 semitones, or with the plugin bypassed,
it adds none. Ableton makes up for the delay automatically, so your tracks stay in time.

| Section | Delay while on |
|---|---|
| Compressor | None, unless Max lookahead (adds that much) or Oversampling (a little) is on |
| Transpose | 2 ms down, 7 ms up |
| Doubler | 0.25 ms (Live mode), about 0.7 s (Studio mode) |
| Envelope filter, Fuzz, Tremolo, Delay, Reverb | None |

When the delay changes (a section with delay switched on or off), Ableton moves the track to stay in time.
For playing live through the plugin, keep the sections with delay to what you need.

**CPU:** a section that is off uses no CPU, and so does a view that is off or not showing. The Compressor's heaviest
settings are its feedback styles (Vari-Mu, Classic, Tube Opto) with high oversampling. The Fuzz uses about half as
much when the left and right side are the same (a mono guitar) as when they differ.

---

## 14. Questions and problems

**The Doubler, Delay or Reverb does nothing.** They need a stereo track (and so does the Tremolo's Pan type). In Ableton every track is stereo; in other
hosts check that the track is not mono.

**The Compressor's External source does nothing.** Choose the side-chain track in Ableton (the **Sidechain** button
at the top of the device, then **Audio From**). Without a side chain it hears silence.

**The hiss between notes gets louder with the Compressor.** Its make-up gain and its Upward stage lift everything
quiet, hiss too. Raise the Compressor's **Floor** (Compression tab) until the hiss stops getting louder: just above
your amp sim's hiss.

**The output is never louder than -0.3 dB.** The safety limiter is on (Size menu). It catches very high feedback and
self-oscillating filters. It never makes anything louder: below -0.3 dB it does nothing at all, and above it, it only
turns the peaks down. Switch it off if you want.

**My MIDI controller does not move anything.** In Ableton, a MIDI track's **MIDI To** must be this track, Guitar Tools.
Then use **MIDI Learn** in the header.

**Where are my presets?** `Documents\Kursat\Guitar Tools\Presets` (or the folder you chose). Your own presets are in
the `User` folder, section presets in `Sections`.

**The window is too small or too big.** Use the **Size** menu in the header, or drag the window's corner. New
instances open at the last size.
