# VocaMIDI - free voice-to-MIDI VST3 plugin (personal use)

Sing, hum or beatbox into a microphone and get MIDI out of it, inside FL Studio
(or any DAW that supports VST3 MIDI output).

> This is an independent project inspired by the idea of voice-to-MIDI tools. It does not
> contain any code from Vochlea Dubler, and it is **not** a 100% feature copy of it. See
> "Not included" below.

## Features

| Area | What it does |
|---|---|
| **Pitch -> notes** | Real-time YIN pitch tracking, note stabilisation (no flicker), velocity from loudness, adjustable response / release |
| **Scale lock** | 17 scales incl. Major, Minors, Pentatonics, Blues, modes, and Carnatic-style Mohanam, Kalyani, Hanumatodi, Mayamalavagowla, Hindolam, Hamsadhwani; any of 12 keys |
| **Transpose / octave** | -24..+24 semitones, +-3 octaves |
| **Pitch bend** | Follows your voice's slides/vibrato, adjustable range (1-24 semitones) |
| **Legato** | Overlapping notes for mono synths |
| **Chords** | Diatonic triads and 7ths in your scale, plus Major, Minor, Power, Sus2, Sus4, Dom7, Min7, Maj7; inversions, bass note, strum 0-150 ms |
| **Triggers (beatbox)** | 4 slots (default Kick/Snare/Hi-hat/Extra). Built-in low/mid/high detection, or **Learn** your own sounds (6 repeats) - saved with your project |
| **Expression** | Loudness -> any CC (default CC11), brightness -> any CC (default CC74) |
| **Output** | Separate MIDI channels for notes and drums, fixed or dynamic velocity, velocity sensitivity, input gain, noise gate with meter, Panic button |
| **Formats** | VST3 plugin (for FL Studio) + Standalone app |

## Not included (honest list)

* Dubler's own trained models and proprietary algorithms.
* Preset browser, MPE output, built-in sound engine, Ableton Link.
* AU/AAX/CLAP formats (VST3 only, plus Standalone).
* Automated testing of the plugin GUI: the DSP core is unit-tested (`tests/core_test.cpp`, 8 tests
  with synthetic voices); the JUCE wrapper and GUI could not be compiled in the environment
  where this was written, so expect to fix small compile errors on first build.

## Get the plugin (no programming needed): build on GitHub for free

1. Create a free GitHub account and a new repository (private is fine).
2. Upload everything from this folder (including the hidden `.github` folder), or:
   ```
   git init && git add -A && git commit -m "VocaMIDI"
   git branch -M main
   git remote add origin https://github.com/<you>/<repo>.git
   git push -u origin main
   ```
3. Open the **Actions** tab -> *Build VocaMIDI*. Wait ~10-20 minutes (it downloads JUCE and compiles).
4. Open the finished run -> **Artifacts** -> download `VocaMIDI-Windows-VST3`.
5. Copy the `VocaMIDI.vst3` folder to `C:\Program Files\Common Files\VST3\`.

If the build fails, open the failed step, copy the red error lines and send them to me - they are
usually one-line fixes.

## Build on your own PC instead

Windows: install Visual Studio 2022 (Desktop C++), CMake, Git. Then:
```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```
Result: `build/VocaMIDI_artefacts/Release/VST3/VocaMIDI.vst3`
(add `-DVOCA_COPY_AFTER_BUILD=ON` and run as Administrator to auto-install).

Run the DSP tests (any OS, no JUCE):
```
g++ -std=c++17 -O2 -I Source/Core tests/core_test.cpp -o core_test && ./core_test
```

## FL Studio setup

1. **Options -> Manage plugins -> Find installed plugins** so FL sees VocaMIDI.
2. **Options -> Audio settings**: use an ASIO driver and a small buffer (<= 256 samples).
3. Mixer: pick your microphone as the input of a mixer track; put **VocaMIDI** in an insert slot of that track.
4. Click the plugin's gear icon (wrapper settings) -> MIDI section -> set **Output port** to e.g. `1`.
5. Add any synth/sampler in the Channel Rack; in its wrapper settings set **Input port** to the same `1`
   (and set the MIDI channel there to match: notes = channel 1, drums = channel 10 by default,
   or change them on the plugin's Output tab).
6. Record-enable / monitor the mic track. Sing - notes appear in the synth.

Menu names can differ slightly between FL versions; search the FL manual for "plugin wrapper MIDI output port".
Use headphones, otherwise the mic hears the speakers.

### Tuning tips
* Gate: the orange line in the meter. Raise it if room noise triggers notes, lower it for quiet singing.
* Dynamic mic close to the mouth works best.
* Beatbox: use short sounds ("b", "ts", "k", "tss"). A deep sustained "boom" is a pitched sound - use a
  consonant instead, or switch the mode to Triggers (drums only).
* Pitch Bend: set your synth's bend range to the same number as the plugin.
* Latency is roughly 20-30 ms for notes and drums plus your audio buffer.

## Files

```
Source/Core/        DSP (FFT, YIN, engine) - no JUCE, unit-tested
Source/Plugin*.cpp  JUCE plugin + GUI
tests/core_test.cpp DSP tests
python/voice2midi.py  simple command-line version (virtual MIDI port, e.g. loopMIDI)
.github/workflows/  free cloud build
```

## Licence

Your own code here: free for you to use and modify. JUCE is dual-licensed (AGPLv3 or commercial);
personal use is fine. If you ever distribute the plugin binary to others, you must follow the AGPLv3
(publish source) or buy a JUCE licence.
