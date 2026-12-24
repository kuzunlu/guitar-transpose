# Makes the files of a GitHub release on this computer (no GitHub Actions):
#   build\dist\Guitar-Tools-vX.Y.Z.zip        (VST3 folder + standalone app + third-party notices)
#   build\dist\Guitar-Tools-Setup-X.Y.Z.exe   (the installer, Inno Setup 6)
#   build\dist\notes.md                       (text for the release page)
# Run it on a tagged commit with no uncommitted changes:
#   git tag vX.Y.Z
#   powershell -ExecutionPolicy Bypass -File scripts\make-release.ps1
# Add -Publish to also push main and the tag, and create the GitHub release with gh:
#   powershell -ExecutionPolicy Bypass -File scripts\make-release.ps1 -Publish
# Copied from Guitar Lab's tools\make-release.ps1.

param([switch]$Publish)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path -Parent $PSScriptRoot)

# A release is always an exact tag, built from committed code.
$tag = git describe --tags --match "v[0-9]*"   # v0.1.0 on the tag itself, v0.1.0-2-gabc1234 after it
if ($LASTEXITCODE -ne 0 -or -not $tag -or $tag.Contains('-')) { throw "This commit has no version tag. Tag it first: git tag vX.Y.Z" }
if (git status --porcelain --untracked-files=no) { throw "There are uncommitted changes. Commit them first." }
$number = $tag.Substring(1)   # v0.1.0 -> 0.1.0

# The version in CMakeLists.txt is the one the plugin shows and reports to the DAW; it must match the tag.
if (-not (Select-String -Path CMakeLists.txt -SimpleMatch "VERSION $number " -Quiet)) { throw "CMakeLists.txt project() VERSION is not $number." }

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
          "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
          "$env:ProgramFiles\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup 6 was not found." }

# test.bat builds the Release VST3, the standalone app and the tests, then runs the tests.
cmd /c .\scripts\test.bat Release   # ".\": cmd may not search the current folder (NoDefaultCurrentDirectoryInExePath)
if ($LASTEXITCODE -ne 0) { throw "Build or tests failed." }

& $iscc /Q "/DAppVersion=$number" installer\GuitarTools.iss
if ($LASTEXITCODE -ne 0) { throw "The installer build failed." }

$built = "build\Release\plugin\TransposePlugin_artefacts\Release"
$out = "build\dist"   # not build\release: Windows ignores case, and build\Release is the build itself
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force "$out\files" | Out-Null
Copy-Item -Recurse "$built\VST3\Guitar Tools.vst3" "$out\files\"
Copy-Item "$built\Standalone\Guitar Tools.exe" "$out\files\"
Copy-Item "THIRD_PARTY_NOTICES.txt" "$out\files\"
# Windows' own tar writes a standard zip (Compress-Archive in PowerShell 5.1 writes "\" in the paths).
& "$env:SystemRoot\System32\tar.exe" -a -c -f "$out\Guitar-Tools-$tag.zip" -C "$out\files" "Guitar Tools.vst3" "Guitar Tools.exe" "THIRD_PARTY_NOTICES.txt"
if ($LASTEXITCODE -ne 0) { throw "Making the zip failed." }
Remove-Item -Recurse -Force "$out\files"
$installer = "Guitar-Tools-Setup-$number.exe"
Copy-Item "build\installer\$installer" "$out\"

$notes = @'
**Guitar Tools** by Kursat: a **Compressor**, an **Envelope filter**, **Transpose**, a warm **Fuzz**, a guitar **Doubler**, a **Tremolo**, a **Delay** and a **Reverb** in one VST3 plugin, made for Ableton Live on Windows.

**Manual:** [docs/MANUAL.md](https://github.com/kuzunlu/guitar-transpose/blob/main/docs/MANUAL.md) explains every section and control. Hover over any control in the plugin for a short explanation.

**Easiest:** run `INSTALLER`, then rescan plugins in Ableton (Options > Preferences > Plug-ins > Rescan). It shows up under **Kursat**.
It installs the VST3 into `C:\Program Files\Common Files\VST3\` and the standalone app into `C:\Program Files\Guitar Tools\`.

**Or by hand:** unzip `Guitar-Tools-TAG.zip`, copy the `Guitar Tools.vst3` folder to `C:\Program Files\Common Files\VST3\`, then rescan plugins.

**Doubler:** put the plugin on a **stereo** track, after your amp sim, and tick **Doubler**. Takes = 2 gives a double (original left, a new take right). Every take plays each note a little early or late, a little sharp or flat, louder or softer, like a player recording the part again. The original moves too, so no take is always first. **New takes** rolls a new set. Hover over any control for help.
- 2 takes (double) is the main feature. 4 takes (quad) is **beta**: it can still sound a bit phasey.
- **Doubler mode = Studio** (for recorded tracks): listens ahead to find every pick, lets takes come early as well as late, and gives the copies new overtone detail. It adds about 0.7 s of delay, which Ableton makes up for on playback. Live mode adds only 12 samples.

**New in 0.8.0:** a much better Reverb and a cleaner Delay.
- **Reverb:** a new core for Modern, Plate, Chamber and Shimmer. The tail is smoother and less metallic, it gets dense faster, and the highs ring as long as they should. It also uses less CPU.
- **Plate:** the highs now arrive just before the lows, as in real steel.
- **A new Vintage style**, in the spirit of the early digital reverbs. Choose a **Type** (Hall, Plate, Room, or Classic, the old one), an **Era** (Dark and a little grainy, Bright and slightly rough, or Clean) and a **Movement** (an even Chorus, or Random).
- **Two new reverb styles:** **Cloud**, a huge, soft space that swells up slowly, and **Reverse**, where every note swells up and then stops.
- **Delay:** clean echoes keep their highs, repeat after repeat. Before, they got darker every time, even in the Clean Digital style.
- **Delay, tape styles:** **Flutter** now works as it should. Before, you could hardly hear it at any setting.
- **Delay:** Diffusion is smoother, and the delay uses about half the CPU with oversampling on.
- 6 new factory presets: Dark Old Hall, Digital Plate Lead, Grainy Room, Cloud Swell, Reverse Swell and Fuzz in Reverse. Vintage Hall uses the new Hall.
- Moving the reverb's Space or Thickness knob fast no longer clicks.
- Fixed: the Shimmer controls could stay gray after you chose the Shimmer style.
- Projects saved before keep all their settings, but the Reverb and the tape styles of the Delay sound a little different. Projects with the Vintage reverb open with Type Classic and keep that sound.

**New in 0.7.0:** a warm **Fuzz** pedal, and cleaner older sections.
- **Fuzz** (between Transpose and the Doubler, on its own tab), with four voices: Velvet, Wool, Rasp and Octave. It adds no delay.
  - **Warmth** sets how much even overtone there is, and keeps that share whether you play loud or soft. **Bloom** lets it grow while a note rings.
  - **Clarity** fuzzes the parts of a chord apart from each other, so chords stay clear.
  - **Touch** cleans the fuzz up when you play softer. **Starve** sounds like a dying battery. Also Tight, Body, Pickup load, Tone, Mids, a Gate and Mix.
  - **Using an amp sim?** Put Guitar Tools in front of it for the Fuzz and switch the Fuzz's **Speaker** off. Without an amp sim, leave Speaker on.
  - 7 factory presets: Warm Fuzz, Blooming Lead, Wool Wall, Tight Rasp, Octave Fuzz, Dying Battery and Clean-up Fuzz.
- **Envelope Filter:** Drive is much cleaner on high notes: it no longer adds out-of-tune tones. With Drive at 0 it sounds exactly as before.
- **Delay and Reverb:** Drive and the output saturation (Delay), and Character, Decay and Brightness (Reverb) no longer click when they jump, for example from automation or a mouse click.
- Projects saved before open with the Fuzz off.

**New in 0.6.3:** Transpose follows bends and vibrato, and a more natural Doubler.
- **Transpose bends and vibrato:** on a single clear note, Transpose now follows the moving pitch closely, so bends and vibrato stay in tune. Chords work as before. Best with Mix 100 % on a clean guitar signal, before the amp sim.
- **Doubler:** a held note keeps its timing (before, the copy could drift in the middle of a note). Each new pick gives the copy a slightly different attack and tone, like a new pluck. The copy can start a little out of tune and then settles, like a real string. Picks are found better on compressed and distorted leads, and a held chord gives fewer false picks. Projects saved before keep their settings, but the Doubler sounds a little different.
- **Doubler mode** (Live or Studio) moved from the Transpose controls to the Doubler controls, because it only changes the Doubler.
- Knob values now show their units, for example "8 ms", "5 cents" or "50%".
- Delay: bigger, brighter text, and the Modulation source list scrolls, so every source (even the last XY pad) can be reached.
- Fixed: the meters and views could stay still when the plugin window first opened, until you changed tabs.

**New in 0.6.2:** easier to use with a touchpad.
- **Knobs everywhere:** every slider is now a knob, laid out in rows with the name above and the value below. Clear ticks mark the range, a yellow tick marks the starting value, and a glowing green pointer shows the value. **Double-tap** a knob (or Ctrl+click it) to go back to its starting value.
- **Big on/off buttons:** each section's tick box is now a big button with a power sign and the section's name, easy to hit.
- **Delay and Reverb EQ:** one click on empty space adds a band, a click on a band switches it off or on, and a double-click removes it. A **power button** right beside the EQ button switches the whole EQ off and on from any view; the bands are kept.
- **Reverb and Transpose Mix** now work like the Delay's: up to 50 % your dry guitar stays at full level and only the effect comes up; above 50 % the dry fades out. Before, the guitar got quieter as soon as you raised the Mix. Projects saved before with a Mix between 0 and 100 % will have more effect and a louder dry guitar.
- The room list on the word Space (Reverb) is gone; Space is a plain knob.

**New in 0.6.1:** for the quacky, talking envelope filter sound.
- **LFO smooth** on the Envelope Filter: how much the steps of Square, the ramps and Random are rounded. 0 % = hard jumps (still without clicks), for the "talking robot" sound of Random. Projects saved before keep the rounding they had (15 %).
- 3 new factory presets: **Duck Quack** (a vocal quack with half of the plain guitar mixed in), **Synth Talk** and **Robot Steps** (the filter jumps to a new place on every 16th note). The manual has recipes for them.

**New in 0.6.0:** two new sections, each on its own tab. They add no delay and work on mono tracks too.
- **Envelope Filter** (right after the Compressor): a filter that moves with your playing (envelope filter, touch wah), with a wave (auto wah, also in time with the song) or with the **Pedal** control (link it to an expression pedal with MIDI Learn: a wah pedal). Wah, low pass, band pass, high pass, peak and notch, 12 or 24 dB, Resonance, Drive, From/To range, Sensitivity, Attack, Release, Up or Down, a stereo LFO and Mix. The picture shows the filter's curve, the range, how hard you play and where the filter was.
- **Tremolo** (after the Doubler, before the Delay, so the echoes repeat the pulse): Standard, Optical, Bias, **Harmonic** (the lows and highs take turns, with its own Crossover, Split and Balance) and Pan. Six wave shapes with Smooth and Symmetry, Rate or tempo Sync, Depth, stereo phase, Restart on pick, Rise, and your playing can change the depth and the speed.
- 8 new factory presets (Classic Tremolo, Harmonic Tremolo, Opto Throb, Stereo Pan, Stutter 1/16, Funk Quack, Auto Wah, Wah Pedal), section presets for both, and a manual chapter for each with pictures.

**Fixed in 0.5.3:** the Compressor made the hiss between notes louder and louder after you played (by up to 13 dB with the Lead Sustain and Country Squash presets, 24 dB with the Upward style). Its make-up gain and Upward stage lifted the hiss too. A new **Floor** control (Compression tab, -60 dB for new instances and the factory presets) stops that: below it, the guitar gets no make-up and no lift, so the hiss comes out at the level it went in, and a pick no longer starts with a pop. Notes above the Floor sound exactly as before. Projects saved before open with it off.

**New in 0.5.2:** an **EQ** on the Delay and on the Reverb: up to 8 bands, every type (bells, shelves, cuts up to 96 dB/oct, notch, band pass, tilt), each band on stereo, left, right, mid or side, with the spectrum behind the curves. It shapes only the echoes or the reverb, never your dry guitar. The **EQ** button in each tab's header shows it.

**Changed in 0.5.2:**
- Sliders and knobs follow the mouse both ways: right or up = more, left or down = less.
- Delay **Feedback** goes up to 100 % (it went to 200 %, which made the echoes grow louder and louder).
- The Reverb's Post EQ is now part of the new EQ. Projects and presets keep their settings (only its automatic level correction is gone).
- The Delay's "Filters after" switch is gone: the EQ does that job now. Projects that used it get those filters in the EQ.
- The manual explains every Delay and Reverb control, with pictures.

**Fixed in 0.5.2:** after closing and opening the plugin window, it came back at half size. It now keeps the size you set.

**Changed in 0.5.1:**
- A preset is now a full snapshot: it saves and loads every control, the Mix and the View switches too. Lock Mix is gone.
- **Freeze** (Delay and Reverb) is a plain on/off switch: click to switch it on, click again to let it go. Holding the mouse no longer matters.
- The manual has pictures: every tab, and drawings of the signal chain, the compression curve and attack/hold/release.

**New in 0.5.0:** a **Compressor**, first in the chain (Compressor tab): a full studio compressor.
- 16 styles: clean and exact, punchy, smooth, upward, multiband, tube, optical and vintage kinds, plus **Expander** (cuts hum and noise between notes) and **Pedal** (like a guitar compressor pedal).
- Threshold, Ratio up to infinity, Knee, Range, Attack, Release, Auto release, Hold, Lookahead, and an **Upward** stage with every style that lifts quiet notes.
- **Auto gain** Off / Static / Dynamic, with a Gain control on top. Mix up to 200 %, Dry level (parallel compression), Delta (hear what it takes away), Character (Tube, Diode, Bright, Tape), oversampling up to 32x.
- A **side chain** with a 6-band EQ and its spectrum. It can listen to the guitar, another track (Ableton's Sidechain chooser), tempo pulses or MIDI notes; stereo link and Mid/Side modes; Audition.
- A level history, the curve with a live dot, meters, and loudness (LUFS, true peak).
- **Learn:** play for 10 seconds; it sets Threshold and Gain for you, once.
- Five factory presets: Gentle Glue, Country Squash, Lead Sustain, Quiet Between Notes, Tempo Pump.

**Changed in 0.5.0:** a section that is switched off now adds no delay. With every section off, or the plugin bypassed, the plugin has no delay at all (it was 2.25 ms).

**Fixed in 0.5.0:** the Reverb's and Delay's live views and section meters did not move after you switched to their tab.

**New in 0.4.0:** a new Transpose.
- **Live** (while you play): our own engine, 2 ms of delay for down-shifts and 7 ms for up-shifts (was 40 ms), in tune, and held chords stay steady. It is now used in both Modes; the Mode switch only changes the Doubler.
- **Studio render** (new tab): drop a recorded DI file (or drag the clip from Ableton), press Render, and drag the result back onto a track. It works on the whole recording at once, not in real time (about 1.2 s per second of audio), for the best quality. You choose where the files go.
- **Tone match**: a shifter moves your pickup's tone peak down with the notes, which sounds dull and woolly. Tone match puts it back. Press **Learn** and play for 20 seconds: it sets Pickup and Resonance for your guitar once. Projects and presets saved before keep their sound (Tone match off).

**New in 0.3.1:** fixed: with Trails on, a delay style with tape hiss kept hissing (and using CPU) after the Delay was switched off. Many more automatic tests of the whole plugin (MIDI, tempo sync, saved projects, presets, the window and the mouse).

**New in 0.3.0:** the **Delay** (below), a safety limiter on the output (nothing above -0.3 dB; Size menu), level meters with a clip light for every section, **Trails** (switched off or bypassed, the delay and reverb ring out), Delay and Reverb **section presets** (load one section without touching the others), the reverb's controls can be modulated, a cleaner Shimmer (no flutter on held notes), and the plugin now tells Ableton how long its tail is.

**Delay** (Delay tab; a switch puts it before or after the Reverb): a full studio delay. Single, Dual, Ping-Pong and Rhythm modes; 1 ms to 4 s or synced (1/64 to 2 bars, dotted, triplet), tap tempo; Tape (the pitch bends when the time moves) or Fade; feedback up to 200 % with cross feedback; groove, feel and accent; 16 taps with patterns and pattern files; **33 echo styles** (tapes, analog pedals, digital units, choruses, radios, distortion, diffusion) with a style editor (saturation types, wobble, flutter, diffusion, tone EQ, noise) and 2x/4x/8x oversampling for clean distortion; six filters in the loop; lo-fi, dynamics, pitch, reverse, freeze and ducking. **Modulation:** 4 XLFOs (LFO or step sequencer), 2 envelopes, 2 envelope followers, 2 MIDI sources and 6 XY pads, 24 slots: drag a source's dot onto a control. The views show every echo lighting up and the filter curve with a spectrum.

**New in 0.2.0:** three more reverb styles (Chamber, Spring, Shimmer), a resizable window (drag the corner, Size menu, fit to screen), an output meter, a soft Bypass (also Ableton's on/off), click-and-hold Freeze, room shortcuts on Space, per-band EQ bypass and multi-select, typed values ("1k", "A4", "2x"), Ctrl+click reset and Shift for fine moves, a default preset, preset details, a preset folder choice and MIDI program changes. Fixed: marking a favourite preset could forget the saved MIDI Learn links.

**Reverb** (Reverb tab, after the Doubler): a full studio reverb. Eight styles (Modern rooms, Vintage digital in four types, Plate, Chamber, Spring with its "drip", Shimmer whose tail climbs in pitch, Cloud, Reverse), one Space knob from a small room to a cathedral, Decay Rate, Predelay (also tempo-synced), Character, Thickness, Distance, Brightness, Width, Ducking, Auto Gate and Freeze. A 6-band **Decay Rate EQ** sets how long each frequency rings, a 6-band **Post EQ** (cuts up to 96 dB/oct, each band on stereo, left, right, mid or side) shapes the tone. The view shows the spectrum (Post or Pre+Post), the decay time per frequency and both EQs: drag the dots, mouse wheel for width, double-click to add, right-click for more. **Drop an impulse response (WAV/AIFF) on the window** to set the reverb from a real room.

**In the header:** presets (search, favourites, tags, author and description, default preset, MIDI program changes; factory presets appear in Documents\Kursat\Guitar Tools\Presets the first time you open the list), Undo/Redo, A/B/Copy, **MIDI Learn** (send MIDI to this track: on a MIDI track set MIDI To = this track, Guitar Tools), Bypass and Size.

**CPU:** every section that is switched off uses no CPU and adds no delay; the views can be switched off too.

**Transpose (beta):** shifts the guitar up or down in semitones: 2 ms of delay down, 7 ms up, with Tone match. For recorded tracks, the **Studio render** tab gives the best quality (not real time).

Needs 64-bit Windows. The installer is not signed, so Windows SmartScreen may warn: choose More info > Run anyway.
'@
$notes.Replace('INSTALLER', $installer).Replace('TAG', $tag) | Out-File -Encoding utf8 "$out\notes.md"

Write-Host ""
Write-Host "Release files for $tag are in $((Resolve-Path $out).Path):"
Get-ChildItem $out | ForEach-Object { Write-Host "  $($_.Name)" }

if ($Publish)
{
    git push origin main
    if ($LASTEXITCODE -ne 0) { throw "git push failed." }
    git push origin $tag
    if ($LASTEXITCODE -ne 0) { throw "Pushing the tag failed." }
    gh release create $tag "$out\$installer" "$out\Guitar-Tools-$tag.zip" --title "Guitar Tools $tag" --notes-file "$out\notes.md"
    if ($LASTEXITCODE -ne 0) { throw "gh release create failed." }
    Write-Host "Published $tag."
}
