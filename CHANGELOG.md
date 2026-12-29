# Changelog

## 2.0.0

Not released yet. Conservative is now a pitch editor and nothing else.

### Gone

- The denoiser, the EQ, Thin, Air, Breath, Sss, Smooth, Double, Haze, the presets, and the Mix and Output knobs. **Projects that use them will sound different.** Export finished tracks as audio before you install this.
- The pencil. Lines drawn in version 1 become notes at the same pitch, with as much vibrato as the line kept.

### New

- **A new pitch engine.** It takes each cycle of the voice apart into harmonics and breath, and moves the harmonics all the way up. Version 1 left everything above 4 kHz at the old pitch.
- **Vibrato, Drift, Formant and Level for every note.** Version 1 had one formant knob for everything.
- **Slides stay slides.** Correcting two notes that are sung in one go keeps the way from one to the other.
- **No delay.** Version 1 was 43 ms late, which Logic had to make up for.
- **Next to no work for the processor** while it plays. Everything is worked out beforehand, on a thread that sleeps when nothing changes.
- **Stereo recordings** stay stereo.
- **The key** is found by itself.
- The window looks like Pitchy and Noise Suppression.
- A VST3 as well as the Audio Unit.

### From version 1

- Projects open with their vocal, key and notes. The formant knob is now set on every note. If Edits was off, Bypass is on.
- Automation of the controls that are gone does nothing.

## 1.0.0

The first version.
